// Windows only: when the game crashes, a text file beside its log (crash-<date>-<time>.txt) with what is needed to find
// the cause (NOTES.md "Crash reports"). Nothing is sent anywhere, and Windows still sees the crash: every handler here
// passes it on.
//
// The crash may have damaged the heap, used up the stack or left a lock taken. So the report is written by a thread of
// its own, made at start and asleep since, from static buffers and with system calls only; the crashed thread just wakes
// it and waits, for a limited time. tools/crash_lookup.py turns the report's offsets back into functions.
#ifdef _WIN32
#include "../decomp/rc_disc.h"
#include "../decomp/rc_decomp.h" // (before windows.h, whose macros are some of its names)

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

extern "C" {
#include "fiber.h"
}
#include "crash_text.h"
#include "runtime/ps2_crash_info.h"

#ifndef RC_BUILD_VERSION
#define RC_BUILD_VERSION "unknown"
#endif

namespace {

constexpr DWORD kStackForHandlers = 32u * 1024u; // left to every thread after a stack overflow
constexpr DWORD kWaitMs = 10000u;
constexpr DWORD kAbort = 0xE0524341u; // ours, for abort(): not a Windows exception

HANDLE g_wake, g_done;
DWORD g_writer;                        // the report thread's id
std::atomic<long> g_crashed{0};        // the first crash is the one reported
EXCEPTION_RECORD g_record;
CONTEXT g_context;
DWORD g_thread, g_mainThread;
LPTOP_LEVEL_EXCEPTION_FILTER g_before; // the C runtime's

wchar_t g_folder[1024]; // for the report, with a separator at its end
wchar_t g_log[1024];    // the session log; empty: none
char g_user[256];       // the profile folder's name
size_t g_userLength;
char g_windows[64];
uint8_t *g_module;      // the game's
uint32_t g_moduleSize, g_moduleStamp;
using QueryThread = LONG(NTAPI *)(HANDLE, int, void *, ULONG, ULONG *);
QueryThread g_query; // NtQueryInformationThread, for a thread's name

// --- The report's text: a static buffer, written out line by line --------------------------------------------------
HANDLE g_file = INVALID_HANDLE_VALUE;
char g_line[4096], g_clean[4096];
size_t g_length;

void put(const char *text, size_t n)
{
    for (size_t i = 0; i < n && g_length < sizeof g_line; ++i)
        g_line[g_length++] = text[i];
}
void put(const char *text) { put(text, std::strlen(text)); }
void number(uint64_t v, unsigned digits = 1)
{
    char t[24];
    unsigned n = 0;
    do
        t[sizeof t - ++n] = static_cast<char>('0' + v % 10u);
    while ((v /= 10u) != 0u || n < digits);
    put(t + sizeof t - n, n);
}
void hex(uint64_t v, unsigned digits = 1)
{
    char t[16];
    unsigned n = 0;
    do
        t[sizeof t - ++n] = "0123456789abcdef"[v & 15u];
    while ((v >>= 4) != 0u || n < digits);
    put("0x");
    put(t + sizeof t - n, n);
}
void endLine()
{
    size_t n = rc::crash::withoutUser(g_line, g_length, g_clean, sizeof g_clean - 2, g_user, g_userLength);
    g_length = 0;
    g_clean[n++] = '\r';
    g_clean[n++] = '\n';
    DWORD written;
    WriteFile(g_file, g_clean, static_cast<DWORD>(n), &written, nullptr);
}
void line(const char *text)
{
    put(text);
    endLine();
}
void line(const char *name, const char *text)
{
    put(name);
    line(*text ? text : "unknown");
}

// Memory that may not be there: copied by the system, so that a bad address is an answer, not a second crash.
bool peek(const void *from, void *to, size_t n)
{
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), from, to, n, &got) && got == n;
}
template <class T> T guest(uint32_t address)
{
    T v{};
    if (rc::g_rdram)
        peek(rc::g_rdram + address, &v, sizeof v);
    return v;
}

// module + offset. The file's name from the system's own list: the loader's lock may be the crashed thread's.
wchar_t g_path[1024];
void place(uint64_t address)
{
    MEMORY_BASIC_INFORMATION m = {};
    const auto *p = reinterpret_cast<const void *>(address);
    const DWORD n = VirtualQuery(p, &m, sizeof m) && m.Type == MEM_IMAGE
                        ? K32GetMappedFileNameW(GetCurrentProcess(), m.AllocationBase, g_path, ARRAYSIZE(g_path)) : 0u;
    if (n == 0u)
    {
        hex(address, 16);
        return;
    }
    const wchar_t *leaf = g_path;
    for (const wchar_t *c = g_path; *c; ++c)
        if (*c == L'\\')
            leaf = c + 1;
    char name[256];
    const int length = WideCharToMultiByte(CP_UTF8, 0, leaf, -1, name, sizeof name, nullptr, nullptr);
    put(length > 0 ? name : "?");
    put("+");
    hex(address - reinterpret_cast<uint64_t>(m.AllocationBase));
}

// --- The report's parts ---------------------------------------------------------------------------------------------
const char *exceptionName(DWORD code)
{
    switch (code)
    {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
    case EXCEPTION_IN_PAGE_ERROR: return "a page could not be read from its file";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "division by zero";
    case EXCEPTION_INT_OVERFLOW: return "integer overflow";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "misaligned access";
    case EXCEPTION_BREAKPOINT: return "breakpoint";
    case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "noncontinuable exception";
    case 0xC0000374u: return "damaged heap";
    case 0x20474343u: return "C++ exception nobody caught";
    case kAbort: return "abort()";
    default: return "other";
    }
}

void writeException()
{
    const DWORD code = g_record.ExceptionCode;
    put("Exception: ");
    if (code != kAbort)
    {
        hex(code, 8);
        put(", ");
    }
    put(exceptionName(code));
    if ((code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR) && g_record.NumberParameters >= 2)
    {
        const ULONG_PTR kind = g_record.ExceptionInformation[0];
        put(kind == 0 ? ", reading " : kind == 1 ? ", writing " : ", running ");
        hex(g_record.ExceptionInformation[1]);
    }
    put(", at ");
    place(g_context.Rip);
    endLine();

    // The thread's name: the system's copy, straight into a buffer of ours (ThreadNameInformation).
    put("Thread: ");
    number(g_thread);
    if (g_thread == g_mainThread)
        put(" (the window's)");
    struct { struct { USHORT length, capacity; wchar_t *text; } name; wchar_t buffer[256]; } info = {};
    if (HANDLE t = g_query ? OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, g_thread) : nullptr)
    {
        if (g_query(t, 38, &info, sizeof info, nullptr) >= 0 && info.name.text && info.name.length)
        {
            char name[256];
            const int n = WideCharToMultiByte(CP_UTF8, 0, info.name.text, info.name.length / 2, name, sizeof name, nullptr, nullptr);
            if (n > 0)
            {
                put(" (");
                put(name, static_cast<size_t>(n));
                put(")");
            }
        }
        CloseHandle(t);
    }
    endLine();
}

void writeRegisters()
{
    static constexpr char kNames[16][4] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
    line("Registers:");
    const DWORD64 *values = &g_context.Rax;
    for (int i = 0; i < 16; ++i)
    {
        put("  ");
        put(kNames[i]);
        put("=");
        hex(values[i], 16);
        if (i % 4 == 3)
            endLine();
    }
}

// The whole stack is walked; of a long one (a stack overflow) the first and the last frames are written.
void writeStack()
{
    constexpr uint32_t kMost = 65536u, kFirst = 40u, kLast = 24u;
    static uint64_t frames[kMost];
    static CONTEXT c;
    c = g_context;
    uint32_t count = 0;
    bool whole = false;
    while (count < kMost)
    {
        frames[count++] = c.Rip;
        // A frame whose return address cannot be read ends the walk; so does one that does not move up the stack.
        const DWORD64 sp = c.Rsp;
        uint64_t word;
        if (!peek(reinterpret_cast<const void *>(sp), &word, sizeof word))
            break;
        DWORD64 base = 0;
        if (RUNTIME_FUNCTION *f = RtlLookupFunctionEntry(c.Rip, &base, nullptr))
        {
            void *data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, nullptr);
        }
        else // a function without unwind data keeps no frame; so does a call to an address with no code
        {
            c.Rip = word;
            c.Rsp += 8;
        }
        if (c.Rip == 0 || c.Rsp <= sp)
        {
            whole = true;
            break;
        }
    }
    put("Stack (");
    number(count);
    line(" frames, program + offset; tools/crash_lookup.py turns the game's into functions):");
    for (uint32_t i = 0; i < count; ++i)
    {
        if (count > kFirst + kLast && i == kFirst)
        {
            i = count - kLast;
            line("  ...");
        }
        put("  ");
        number(i, 2);
        put("  ");
        place(frames[i]);
        endLine();
    }
    if (!whole)
        line("  (no further: the stack's end, or damaged)");
}

// The game's own variables (mainVarG, loadSaveVarG), read from its memory.
void writeGame()
{
    const uint32_t m = rc::sym::mainVarG;
    put("Game: ");
    if (!rc::g_rdram)
    {
        line("not started yet");
        return;
    }
    const int32_t status = guest<int32_t>(m), now = guest<int32_t>(m + 0x8u);
    const bool editorRace = guest<int32_t>(m + 0xcu) != 0;
    switch (now)
    {
    case 0: put("starting"); break;
    case 1: put("the menus"); break;
    case 2: put("the Track Editor"); break;
    case 3: put(editorRace ? "a race on a Track Editor track" : "a race"); break;
    case 4: put("the demo"); break;
    default: put("part "); number(static_cast<uint32_t>(now)); break;
    }
    if (now == 3 || now == 4)
    {
        put(status == 0x20 ? ", over" : status == 0x40 ? ", its results" : "");
        if (guest<int16_t>(m + 0x364u) > 0)
            put(", paused");
        put("; level ");
        number(guest<uint8_t>(m + 0x34au));
        put(", race type ");
        hex(guest<uint32_t>(m + 0x34cu));
        put(", players ");
        number(guest<uint8_t>(m + 0x369u));
        put(", computer cars ");
        number(guest<uint8_t>(m + 0x36au));
        put(guest<uint8_t>(m + 0x368u) ? ", split screen" : "");
        put(guest<int32_t>(m + 0x394u) ? ", reversed" : "");
        put(guest<int32_t>(m + 0x398u) ? ", mirrored" : "");
    }
    put("; the game's clock ");
    number(guest<uint32_t>(m + 0x1cu));
    put(" ms, status ");
    number(static_cast<uint32_t>(status));
    endLine();

    const int32_t state = guest<int32_t>(rc::sym::loadSaveVarG + static_cast<uint32_t>(offsetof(rc::sLoadSaveClass, status)));
    put("Memory card: ");
    put(state <= 4                  ? "idle"
        : state == 5                ? "reading its folder"
        : state >= 6 && state <= 10 ? "formatting"
        : state >= 11 && state <= 29 ? "saving a track"
        : state >= 35 && state <= 39 ? "asking about saving a track"
        : state >= 40 && state <= 41 ? "asking about loading a track"
        : state >= 42 && state <= 43 ? "loading a track"
        : state >= 46 && state <= 68 ? "saving the game"
        : state >= 69 && state <= 70 ? "loading the game"
                                     : "showing a message or a question");
    put(" (state ");
    number(static_cast<uint32_t>(state));
    put(", the last one the save and load screens were in)");
    endLine();
}

void writeLog()
{
    if (!g_log[0])
    {
        line("The log: none (the output goes elsewhere)");
        return;
    }
    const HANDLE f = CreateFileW(g_log, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE)
    {
        line("The log: could not be read");
        return;
    }
    line("The log's last lines:");
    static char text[24u * 1024u];
    LARGE_INTEGER size = {}, at = {};
    GetFileSizeEx(f, &size);
    at.QuadPart = size.QuadPart > static_cast<LONGLONG>(sizeof text) ? size.QuadPart - static_cast<LONGLONG>(sizeof text) : 0;
    SetFilePointerEx(f, at, nullptr, FILE_BEGIN);
    DWORD n = 0;
    ReadFile(f, text, sizeof text, &n, nullptr);
    CloseHandle(f);
    // Back from the end by 60 lines, to the start of one.
    size_t start = n;
    for (int lines = 0; start > 0; --start)
        if (text[start - 1] == '\n' && ++lines > 60)
            break;
    if (start == 0 && at.QuadPart)
        while (start < n && text[start++] != '\n') {}
    while (start < n)
    {
        size_t end = start;
        while (end < n && text[end] != '\n')
            ++end;
        size_t length = end - start;
        if (length && text[start + length - 1] == '\r')
            --length;
        put("  ");
        put(text + start, length);
        endLine();
        start = end + 1;
    }
}

void writeReport()
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    static wchar_t path[1200];
    size_t n = 0;
    for (const wchar_t *c = g_folder; *c; ++c)
        path[n++] = *c;
    for (const wchar_t *c = L"crash-"; *c; ++c)
        path[n++] = *c;
    const auto digits = [&](unsigned v, unsigned count) { for (unsigned i = count; i-- > 0; v /= 10u) path[n + i] = static_cast<wchar_t>(L'0' + v % 10u); n += count; };
    digits(t.wYear, 4);
    digits(t.wMonth, 2);
    digits(t.wDay, 2);
    path[n++] = L'-';
    digits(t.wHour, 2);
    digits(t.wMinute, 2);
    digits(t.wSecond, 2);
    for (const wchar_t *c = L".txt"; *c; ++c)
        path[n++] = *c;
    path[n] = 0;
    g_file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_file == INVALID_HANDLE_VALUE)
        return;
    line("RC Revenge Pro: Re-Amped crash report");
    line("This file stays on this computer unless you send it. Your user name is left out of the paths.");
    line("");
    put("When: ");
    number(t.wYear, 4); put("-"); number(t.wMonth, 2); put("-"); number(t.wDay, 2); put(" ");
    number(t.wHour, 2); put(":"); number(t.wMinute, 2); put(":"); number(t.wSecond, 2);
    endLine();
    line(rc::disc::europe() ? "Version: " RC_BUILD_VERSION ", disc SLES-50077" : "Version: " RC_BUILD_VERSION ", disc SLUS-20153");
    put("Program: stamp ");
    hex(g_moduleStamp, 8);
    put(", size ");
    hex(g_moduleSize);
    endLine();
    line("Windows: ", g_windows);
    line("Renderer: ", ps2x::crashinfo::g_renderer);
    line("Graphics card: ", ps2x::crashinfo::g_gpu);
    line("Settings: ", ps2x::crashinfo::g_settings);
    writeException();
    writeStack();
    writeGame();
    writeRegisters();
    writeLog();
    FlushFileBuffers(g_file);
    CloseHandle(g_file);
}

DWORD WINAPI writer(void *)
{
    WaitForSingleObject(g_wake, INFINITE);
    writeReport();
    SetEvent(g_done);
    return 0;
}

// --- The handlers ---------------------------------------------------------------------------------------------------
void report(const EXCEPTION_RECORD *record, const CONTEXT *context)
{
    if (GetCurrentThreadId() == g_writer) // the report itself crashed: what is written stays, the game ends as it would
    {
        SetEvent(g_done);
        return;
    }
    if (g_crashed.exchange(1) == 0)
    {
        g_record = *record;
        g_context = *context;
        g_thread = GetCurrentThreadId();
        SetEvent(g_wake);
    }
    WaitForSingleObject(g_done, kWaitMs); // (manual reset: also for a second thread's crash meanwhile)
}

LONG WINAPI onUnhandled(EXCEPTION_POINTERS *e)
{
    // The C runtime's first: it turns some exceptions into signals and may carry on.
    const LONG answer = g_before ? g_before(e) : EXCEPTION_CONTINUE_SEARCH;
    if (answer != EXCEPTION_CONTINUE_EXECUTION)
        report(e->ExceptionRecord, e->ContextRecord);
    return answer;
}

// The game's own code runs on fibers, whose stacks end before Windows' last resort (third_party/ico_platform/fiber.c).
void onFiberCrash(void *pointers)
{
    const auto *e = static_cast<EXCEPTION_POINTERS *>(pointers);
    report(e->ExceptionRecord, e->ContextRecord);
}

// A damaged heap ends the process without the last resort; only this sees it.
LONG WINAPI onFirstChance(EXCEPTION_POINTERS *e)
{
    if (e->ExceptionRecord->ExceptionCode == 0xC0000374u)
        report(e->ExceptionRecord, e->ContextRecord);
    return EXCEPTION_CONTINUE_SEARCH;
}

void onAbort(int)
{
    // (Returning from here, abort() ends the process as it would have.)
    static EXCEPTION_RECORD record;
    static CONTEXT context;
    RtlCaptureContext(&context);
    record.ExceptionCode = kAbort;
    report(&record, &context);
}

// Every thread: room for the handlers after a stack overflow.
void NTAPI onThread(void *, DWORD reason, void *)
{
    if (reason == DLL_THREAD_ATTACH || reason == DLL_PROCESS_ATTACH)
    {
        ULONG bytes = kStackForHandlers;
        SetThreadStackGuarantee(&bytes);
    }
}

// --- RC_CRASH_TEST=<game|reader|window>-<null|call|stack|abort|terminate|heap|fastfail>[@<count>]: a crash on purpose ----------
ps2x::crashinfo::Place g_testPlace;
char g_testKind[16];
long g_testCount;

__attribute__((noinline)) int deeper(volatile int *p, int n)
{
    volatile int here[64];
    here[n & 63] = *p;
    return deeper(here, n + 1) + here[(n + 1) & 63];
}

void onTest(ps2x::crashinfo::Place place)
{
    if (place != g_testPlace || --g_testCount != 0)
        return;
    std::fprintf(stderr, "[crash-test] %s\n", g_testKind);
    const auto is = [](const char *kind) { return std::strcmp(g_testKind, kind) == 0; };
    volatile uintptr_t bad = 0x10;
    if (is("null"))
        *reinterpret_cast<volatile int *>(bad) = 1;
    else if (is("call"))
        reinterpret_cast<void (*)()>(bad)();
    else if (is("stack"))
    {
        volatile int start = 0;
        std::fprintf(stderr, "%d\n", deeper(&start, 0));
    }
    else if (is("abort"))
        std::abort();
    else if (is("terminate"))
        std::terminate();
    else if (is("fastfail")) // no handler here sees it: the launcher's report
        __fastfail(FAST_FAIL_FATAL_APP_EXIT);
    else if (is("heap"))
    {
        auto *a = static_cast<char *>(HeapAlloc(GetProcessHeap(), 0, 64)), *b = static_cast<char *>(HeapAlloc(GetProcessHeap(), 0, 64));
        std::memset(a - 64, 0x5A, 256);
        HeapFree(GetProcessHeap(), 0, a);
        HeapFree(GetProcessHeap(), 0, b);
        for (int i = 0; i < 1000; ++i)
            std::free(std::malloc(64));
    }
}

void readTest()
{
    const char *v = std::getenv("RC_CRASH_TEST");
    if (!v || !*v)
        return;
    const char *dash = std::strchr(v, '-'), *at = std::strchr(v, '@');
    if (!dash)
        return;
    g_testPlace = v[0] == 'g' ? ps2x::crashinfo::Place::GameFrame : v[0] == 'r' ? ps2x::crashinfo::Place::Reader : ps2x::crashinfo::Place::Window;
    const size_t n = at ? static_cast<size_t>(at - dash - 1) : std::strlen(dash + 1);
    std::memcpy(g_testKind, dash + 1, n < sizeof g_testKind ? n : sizeof g_testKind - 1);
    g_testCount = at ? std::atol(at + 1) : 600;
    ps2x::crashinfo::g_test = &onTest;
}

// --- At start -------------------------------------------------------------------------------------------------------
void findFolder()
{
    // Beside the log, when the output goes to a file; else where the launcher keeps the logs.
    const HANDLE out = GetStdHandle(STD_ERROR_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) == FILE_TYPE_DISK)
    {
        const DWORD n = GetFinalPathNameByHandleW(out, g_log, ARRAYSIZE(g_log), FILE_NAME_NORMALIZED);
        if (n == 0 || n >= ARRAYSIZE(g_log))
            g_log[0] = 0;
    }
    if (g_log[0])
        wcscpy(g_folder, g_log);
    else
    {
        wchar_t base[512];
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, ARRAYSIZE(base));
        if (n == 0 || n >= ARRAYSIZE(base))
            return; // (the working folder)
        wcscpy(g_folder, base);
        // Before the executable is loaded, so its name on the command line says which disc this is.
        const bool europe = rc::disc::europe() || wcsstr(GetCommandLineW(), L"SLES_500.77") != nullptr;
        for (const wchar_t *part : {L"\\rc-revenge-pro", europe ? L"\\eu" : L"\\usa", L"\\logs"})
            wcscat(g_folder, part);
        if (GetFileAttributesW(g_folder) == INVALID_FILE_ATTRIBUTES) // a run without the launcher: the working folder
        {
            g_folder[0] = 0;
            return;
        }
        wcscat(g_folder, L"\\");
    }
    if (wchar_t *slash = wcsrchr(g_folder, L'\\'))
        slash[1] = 0;
}

struct Install
{
    Install()
    {
        g_mainThread = GetCurrentThreadId();
        findFolder();
        wchar_t profile[512];
        const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, ARRAYSIZE(profile));
        if (n && n < ARRAYSIZE(profile))
        {
            const wchar_t *leaf = wcsrchr(profile, L'\\');
            const int length = leaf ? WideCharToMultiByte(CP_UTF8, 0, leaf + 1, -1, g_user, sizeof g_user, nullptr, nullptr) : 0;
            g_userLength = length > 1 ? static_cast<size_t>(length - 1) : 0u;
        }
        const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        g_query = reinterpret_cast<QueryThread>(reinterpret_cast<void *>(GetProcAddress(nt, "NtQueryInformationThread")));
        OSVERSIONINFOW v = {};
        v.dwOSVersionInfoSize = sizeof v;
        if (const auto version = reinterpret_cast<LONG(NTAPI *)(OSVERSIONINFOW *)>(reinterpret_cast<void *>(GetProcAddress(nt, "RtlGetVersion"))))
            if (version(&v) >= 0)
                std::snprintf(g_windows, sizeof g_windows, "%lu.%lu.%lu", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
        g_module = reinterpret_cast<uint8_t *>(GetModuleHandleW(nullptr));
        const auto *header = reinterpret_cast<const IMAGE_NT_HEADERS *>(g_module + reinterpret_cast<const IMAGE_DOS_HEADER *>(g_module)->e_lfanew);
        g_moduleSize = header->OptionalHeader.SizeOfImage;
        g_moduleStamp = header->FileHeader.TimeDateStamp;

        g_wake = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const HANDLE thread = g_wake && g_done ? CreateThread(nullptr, 256u * 1024u, writer, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, &g_writer) : nullptr;
        if (!thread)
            return;
        CloseHandle(thread);
        g_before = SetUnhandledExceptionFilter(onUnhandled);
        AddVectoredExceptionHandler(0, onFirstChance);
        std::signal(SIGABRT, onAbort);
        ico_fiber_set_crash_handler(onFiberCrash);
        readTest();
    }
} g_install;

} // namespace

extern "C" __attribute__((section(".CRT$XLF"), used)) const PIMAGE_TLS_CALLBACK rcCrashThreadCallback = onThread;
#endif
