// The offline oracle: runs the random test of decompiled functions (rc::fuzzCase, the same code as RC_SHADOW_FUZZ) on
// RAM dumps taken from the running game (RC_RAMDUMP), without starting the game. The recompiled originals and the
// native functions are both linked in, so no interpreter is needed. No game thread, window, interrupt or timer runs,
// so results are deterministic.
//
// Each (dump, function) pair runs in a child process forked from the loaded dump, so a function whose original needs
// hardware or a guest wait (which cannot work offline) only ends its own child: it is reported with a reason.
//
//   rc_oracle --elf <SLUS_201.53> --dump <file> [--dump <file>...] [--only a,b] [--cases N] [--seed S] [--jobs J]
//             [--timeout seconds] [--verbose] [--digests]
// --digests also prints a digest of each function's inputs and results on each dump, to compare two machines
// (tools/arm_check/oracle.sh). Windows has no fork: there each child is a new process that takes several functions,
// one after the other, and loads the dump again for each.
// Prints one line per function and a summary; exits 0 if nothing failed, 1 otherwise. tools/oracle.sh wraps it.

#include "rc_decomp.h"
#include "ram_dump.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
#ifdef _WIN32
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// A child's status here is its exit code; it reports a crash itself (onException).
#define WIFEXITED(status) true
#define WEXITSTATUS(status) ((status) & 0xFF)
#define WIFSIGNALED(status) false
#define WTERMSIG(status) 0
static const char *strsignal(int) { return "exception"; }
static int setenv(const char *name, const char *value, int overwrite)
{
    return !overwrite && std::getenv(name) ? 0 : _putenv_s(name, value);
}
static constexpr int SIGALRM = 14;
// Without the DLLs' own endings: with the sound device open, _exit could hang in them.
[[noreturn]] static void endProcess(int code)
{
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
    std::abort();
}
#define _exit endProcess
static const char *const kNull = "NUL";
#else
#include <sys/resource.h>
#include <sys/wait.h>
static const char *const kNull = "/dev/null";
#endif

namespace rc { extern uint64_t *g_fuzzDigest; } // rc_decomp.cpp

namespace {

struct Options
{
    std::string elf;
    std::vector<std::string> dumps;
    std::string only;
    int cases = 300;
    uint64_t seed = 0;
    int jobs = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
    bool digests = false;
    int timeout = 60; // Per job (one function on one dump, all its inputs). BBLoad on a level dump needs more than 20 s while the other jobs share the CPU.
    bool verbose = false;
    std::string known; // file of functions whose differences are known artefacts, one "name reason" per line
};

struct Dump
{
    std::string path;
    std::string label;
    rc::RamDumpHeader header{};
    R5900Context context{};
};

// What one child found for one function on one dump.
enum class Outcome { Ok, Fail, Skip };
struct JobResult
{
    Outcome outcome = Outcome::Skip;
    int cases = 0;
    uint64_t mismatches = 0;
    uint64_t faulted = 0; // inputs not compared because the original faulted (redrawn)
    std::string detail; // first differences, or why it was skipped
    double seconds = 0;
    uint64_t digest = 0; // of the inputs and the original's results
};

bool loadDump(PS2Runtime &runtime, Dump &dump)
{
    std::ifstream in(dump.path, std::ios::binary);
    if (!in.read(reinterpret_cast<char *>(&dump.header), sizeof(dump.header)) ||
        std::memcmp(dump.header.magic, rc::kRamDumpMagic, sizeof(rc::kRamDumpMagic)) != 0)
    {
        std::fprintf(stderr, "oracle: %s is not a RAM dump\n", dump.path.c_str());
        return false;
    }
    if (dump.header.contextSize != sizeof(R5900Context))
    {
        std::fprintf(stderr, "oracle: %s was written by a build with another R5900Context layout; capture it again\n", dump.path.c_str());
        return false;
    }
    PS2Memory &memory = runtime.memory();
    in.read(reinterpret_cast<char *>(&dump.context), sizeof(R5900Context));
    in.read(reinterpret_cast<char *>(memory.getRDRAM()), PS2_RAM_SIZE);
    in.read(reinterpret_cast<char *>(memory.getScratchpad()), PS2_SCRATCHPAD_SIZE);
    in.read(reinterpret_cast<char *>(memory.getVU0Code()), PS2_VU0_CODE_SIZE);
    in.read(reinterpret_cast<char *>(memory.getVU0Data()), PS2_VU0_DATA_SIZE);
    if (!in)
    {
        std::fprintf(stderr, "oracle: %s is truncated\n", dump.path.c_str());
        return false;
    }
    // The dump's thread becomes the running main thread, so native code's runningContext() (guest_call, GuestFrame,
    // stale_stack) sees its registers, as in the game.
    EeScheduler &scheduler = runtime.eeScheduler();
    scheduler.reset(memory.getRDRAM(), dump.context);
    scheduler.bindMainContextForSyscall(dump.context, memory.getRDRAM());
    return true;
}

// --- The child: one function on the loaded dump. ---

// Which run a crash or timeout happened in, for the report. Set by the trampolines around the entry's two functions.
volatile sig_atomic_t g_phase = 0; // 0 setup/harness, 1 original, 2 native
rc::RecompFn g_realOriginal = nullptr, g_realNative = nullptr;

void originalTrampoline(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    g_phase = 1;
    g_realOriginal(rdram, ctx, runtime);
    g_phase = 0;
}

void nativeTrampoline(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    g_phase = 2;
    g_realNative(rdram, ctx, runtime);
    g_phase = 0;
}

void writeRaw(const char *text)
{
    ssize_t ignored = write(STDERR_FILENO, text, std::strlen(text));
    (void)ignored;
}

// A child that crashed or exited early ends with one of these plus its phase (0-2), so the phase survives a log that
// has reached its size limit.
constexpr int kSignalStatus = 10, kExitedStatus = 20;

// The runtime ends the process with exit() on some errors (a jump to an address with no recompiled function): say which
// run it was in, as for a signal, or the parent would blame the setup.
volatile sig_atomic_t g_finished = 0;
void onExit()
{
    static const char *const kPhases[] = {"setup", "original", "native"};
    if (g_finished)
        return;
    char line[96];
    std::snprintf(line, sizeof(line), "\n@@PHASE %s exited\n", kPhases[g_phase]);
    writeRaw(line);
    _exit(kExitedStatus + g_phase); // also in the status: a runaway log may have reached its size limit
}

void onFatalSignal(int signal)
{
    static const char *const kPhases[] = {"setup", "original", "native"};
    char line[96];
    std::snprintf(line, sizeof(line), "\n@@PHASE %s %d\n", kPhases[g_phase], signal);
    writeRaw(line);
    _exit(kSignalStatus + g_phase);
}

#ifndef _WIN32
[[noreturn]] void runChild(rc::Entry &entry, PS2Runtime &runtime, const Options &options, const std::string &logPath)
{
    const int log = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    dup2(log, STDERR_FILENO);
    dup2(log, STDOUT_FILENO);
    close(log);
    // A runaway log (a cut-short original's resume loop) stops growing at 4 MB instead of filling the disk.
    const rlimit size{4u << 20, 4u << 20};
    setrlimit(RLIMIT_FSIZE, &size);
    std::signal(SIGXFSZ, SIG_IGN);
    for (const int signal : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGALRM, SIGTRAP})
        if (signal == SIGALRM || std::getenv("RC_ORACLE_SYSTEM_CRASH") == nullptr) // set: the system reports the crash (Android: adb logcat -b crash)
            std::signal(signal, onFatalSignal);
    alarm(static_cast<unsigned>(options.timeout));
    std::atexit(onExit);
#else
// Runs one function's inputs and writes its result line.
void runCases(rc::Entry &entry, PS2Runtime &runtime, const Options &options)
{
#endif

    g_realOriginal = entry.original;
    g_realNative = entry.native;
    entry.original = &originalTrampoline;
    entry.native = &nativeTrampoline;

    uint8_t *rdram = runtime.memory().getRDRAM();
    const R5900Context live = runtime.eeScheduler().runningContext();
    std::unique_ptr<uint8_t[]> backup;
    if (entry.fuzzWholeRam)
    {
        backup.reset(new uint8_t[PS2_RAM_SIZE]);
        std::memcpy(backup.get(), rdram, PS2_RAM_SIZE);
    }
    const int inputs = entry.fuzzWholeRam ? std::min(options.cases, rc::kFuzzWholeRamInputs) : options.cases;
    // The live test's generator start, so a seed of 0 gives the inputs RC_SHADOW_FUZZ gives.
    uint64_t state = 0x5EEDu + entry.address + options.seed * 0x9E3779B97F4A7C15ull;
    uint64_t mismatches = 0, cutShort = 0, nonZero = 0, wrote = 0, faulted = 0;
    int done = 0;
    uint64_t digest = 0xCBF29CE484222325ull;
    rc::g_fuzzDigest = options.digests ? &digest : nullptr;
    try
    {
        // An input on which the original faulted (rc::fuzzCase) is not compared and another is drawn in its place, up to
        // three times the inputs asked for in all. The draw number is the "iteration" a mismatch reports.
        for (int draw = 0; done < inputs && draw < 3 * inputs; ++draw)
        {
            const rc::FuzzCaseResult result = rc::fuzzCase(entry, rdram, live, &runtime, state, backup.get(), draw, mismatches);
            if (result.cutShort)
            {
                ++cutShort;
                break; // Offline nothing can cut an original short but a wait, which no later input will avoid.
            }
            if (result.faulted)
            {
                ++faulted;
                continue;
            }
            ++done;
            mismatches += result.same ? 0u : 1u;
            nonZero += result.returnedNonZero ? 1u : 0u;
            wrote += result.wroteMemory ? 1u : 0u;
        }
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "\n@@PHASE %s exception: %s\n", g_phase == 2 ? "native" : g_phase == 1 ? "original" : "setup", error.what());
        std::fflush(stderr);
        _exit(3);
    }
    catch (...)
    {
        std::fprintf(stderr, "\n@@PHASE %s exception\n", g_phase == 2 ? "native" : g_phase == 1 ? "original" : "setup");
        std::fflush(stderr);
        _exit(3);
    }
#ifndef _WIN32
    // A log that reached its size limit (an original stuck printing a runtime error) would lose this line, and the parent
    // would take the child for one that exited early: make room for it.
    std::fflush(stderr);
    if (const off_t size = lseek(STDERR_FILENO, 0, SEEK_END); size > static_cast<off_t>((4u << 20) - 4096u))
    {
        if (ftruncate(STDERR_FILENO, (4u << 20) - 4096u) == 0)
            lseek(STDERR_FILENO, 0, SEEK_END);
        writeRaw("\n@@LOG cut to make room for the result\n");
    }
#endif
    std::fprintf(stderr, "\n@@RESULT %d %llu %llu %llu %llu %llu %llx\n", done, (unsigned long long)mismatches, (unsigned long long)cutShort,
                 (unsigned long long)nonZero, (unsigned long long)wrote, (unsigned long long)faulted, (unsigned long long)digest);
    std::fflush(stderr);
#ifdef _WIN32
    entry.original = g_realOriginal;
    entry.native = g_realNative;
}

std::atomic<int64_t> g_deadline{0}; // of the function that runs, steady_clock milliseconds; 0 for none
int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

LONG WINAPI onException(EXCEPTION_POINTERS *)
{
    onFatalSignal(SIGSEGV);
    return EXCEPTION_EXECUTE_HANDLER;
}

// One child process: the functions first..last-1 of the chosen ones on one dump, into its log.
[[noreturn]] void runChildRange(const std::vector<rc::Entry *> &chosen, size_t first, size_t last, PS2Runtime &runtime, const Options &options, Dump dump)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(onException);
    std::signal(SIGSEGV, onFatalSignal);
    std::signal(SIGABRT, onFatalSignal);
    std::atexit(onExit);
    std::thread([] { for (;; Sleep(100)) if (const int64_t at = g_deadline; at != 0 && nowMs() > at) onFatalSignal(SIGALRM); }).detach();
    for (size_t i = first; i < last; ++i)
    {
        std::fprintf(stderr, "\n@@START %zu\n", i);
        std::fflush(stderr);
        if (!loadDump(runtime, dump))
            _exit(2);
        g_deadline = nowMs() + options.timeout * 1000ll;
        runCases(*chosen[i], runtime, options);
        g_deadline = 0;
    }
    g_finished = 1;
    std::fflush(stderr);
    _exit(0);
}
#else
    g_finished = 1;
    _exit(0);
}
#endif

// --- The parent. ---

std::string readLog(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return text;
}

// The lines that explain a failure: the harness's FUZZ lines, else the last runtime message before a crash.
std::string explain(const std::string &log, bool crashed)
{
    std::string out;
    size_t lines = 0, pos = 0;
    std::string lastOther;
    while (pos < log.size())
    {
        size_t end = log.find('\n', pos);
        if (end == std::string::npos)
            end = log.size();
        std::string line = log.substr(pos, end - pos);
        pos = end + 1;
        if (line.empty() || line.rfind("@@", 0) == 0)
            continue;
        if (line.find("FUZZ ") != std::string::npos)
        {
            if (lines++ < 3)
                out += "\n      " + line.substr(0, 220);
        }
        else
            lastOther = line.substr(0, 200);
    }
    if (crashed && !lastOther.empty())
        out += "\n      last message: " + lastOther;
    return out;
}

JobResult parseResult(const std::string &log, int status, int cases)
{
    JobResult result;
    const size_t at = log.rfind("@@RESULT ");
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0 && at != std::string::npos)
    {
        unsigned long long mismatches = 0, cut = 0, nonZero = 0, wrote = 0, faulted = 0;
        int done = 0;
        unsigned long long digest = 0;
        std::sscanf(log.c_str() + at, "@@RESULT %d %llu %llu %llu %llu %llu %llx", &done, &mismatches, &cut, &nonZero, &wrote, &faulted, &digest);
        result.digest = digest;
        result.cases = done;
        result.mismatches = mismatches;
        result.faulted = faulted;
        if (mismatches != 0u)
        {
            // Before checking for a cut-short original: inputs compared before it still count.
            result.outcome = Outcome::Fail;
            result.detail = std::to_string(mismatches) + " of " + std::to_string(done) + " inputs differ" + explain(log, false);
        }
        else if (done == 0 && faulted != 0u && cut == 0u)
        {
            result.outcome = Outcome::Skip;
            result.detail = "the original faulted (an address error) on all " + std::to_string(faulted) + " inputs drawn";
        }
        else if (cut != 0u)
        {
            // An original that waits (a semaphore, vsync, an IOP reply) cannot finish without the game's threads.
            result.outcome = Outcome::Skip;
            result.detail = "original did not return (waits on another thread or the hardware)";
        }
        else
            result.outcome = Outcome::Ok;
        (void)cases;
        return result;
    }
    // Crashed, timed out or threw. Where decides the verdict: in the setup or the original, it cannot run offline; in
    // the native function, while the original ran fine, it is a failure.
    std::string phase = "setup", what;
    const size_t mark = log.rfind("@@PHASE ");
    if (mark != std::string::npos)
    {
        const size_t end = log.find('\n', mark);
        const std::string line = log.substr(mark + 8, end == std::string::npos ? std::string::npos : end - mark - 8);
        phase = line.substr(0, line.find(' '));
        const std::string rest = line.substr(line.find(' ') + 1);
        const int signal = std::atoi(rest.c_str());
        what = rest.rfind("exception", 0) == 0 ? rest
               : signal == SIGALRM            ? "timed out"
               : signal != 0                  ? std::string(strsignal(signal))
                                              : rest;
    }
    else if (WIFEXITED(status) && (WEXITSTATUS(status) / 10 == kSignalStatus / 10 || WEXITSTATUS(status) / 10 == kExitedStatus / 10) &&
             WEXITSTATUS(status) % 10 <= 2)
    {
        static const char *const kPhases[] = {"setup", "original", "native"};
        phase = kPhases[WEXITSTATUS(status) % 10];
        what = WEXITSTATUS(status) >= kExitedStatus ? "exited (log full)" : "crashed (log full)";
    }
    else if (WIFSIGNALED(status))
        what = strsignal(WTERMSIG(status));
    else
        what = "exited " + std::to_string(WEXITSTATUS(status));
    // Inputs compared before the crash still count: a difference among them is a failure, not hidden by the skip.
    size_t compared = 0; // differing inputs reported (fuzzCase prints the first few)
    for (size_t pos = log.find("FUZZ MISMATCH "); pos != std::string::npos; pos = log.find("FUZZ MISMATCH ", pos + 1))
        ++compared;
    result.outcome = phase == "native" || compared != 0 ? Outcome::Fail : Outcome::Skip;
    result.detail = (phase == "native" ? "native " : phase == "original" ? "original " : "setup ") + what +
                    (phase != "native" && compared != 0 ? std::string(", after inputs that differed") : std::string()) +
                    explain(log, true);
    return result;
}

std::vector<std::string> split(const std::string &list)
{
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= list.size())
    {
        const size_t end = std::min(list.find(',', pos), list.size());
        if (end > pos)
            out.push_back(list.substr(pos, end - pos));
        pos = end + 1;
    }
    return out;
}

void usage()
{
    std::fprintf(stderr, "usage: rc_oracle --elf <SLUS_201.53> --dump <file> [--dump <file>...] [--only a,b] [--cases N] "
                         "[--seed S] [--jobs J] [--timeout s] [--verbose] [--digests]\n");
    std::exit(2);
}

} // namespace

int main(int argc, char **argv)
{
    setenv("RC_REALTIME", "0", 0); // pacing B0b: the natives draw the original random numbers (rc_realtime.h)
    Options options;
    std::string childRange; // Windows: "<dump>:<first>:<last>", this process is a child
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string
        {
            if (i + 1 >= argc)
                usage();
            return argv[++i];
        };
        if (arg == "--elf")
            options.elf = value();
        else if (arg == "--dump")
            options.dumps.push_back(value());
        else if (arg == "--only")
            options.only = value();
        else if (arg == "--cases")
            options.cases = std::max(1, std::atoi(value().c_str()));
        else if (arg == "--seed")
            options.seed = std::strtoull(value().c_str(), nullptr, 0);
        else if (arg == "--jobs")
            options.jobs = std::max(1, std::atoi(value().c_str()));
        else if (arg == "--timeout")
            options.timeout = std::max(1, std::atoi(value().c_str()));
        else if (arg == "--known")
            options.known = value();
        else if (arg == "--verbose")
            options.verbose = true;
        else if (arg == "--digests")
            options.digests = true;
        else if (arg == "--child")
            childRange = value();
        else if (arg == "--child-log")
        {
            // (the child opens its own: an inherited one would also be held by the other children)
            const int log = open(value().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            dup2(log, STDERR_FILENO);
            dup2(log, STDOUT_FILENO);
            close(log);
        }
        else
            usage();
    }
    if (options.elf.empty() || options.dumps.empty())
        usage();
    const auto started = std::chrono::steady_clock::now();

    // The runtime without a window, audio, game thread or kernel boot: memory, the GS/VIF plumbing the hardware
    // registers lead to, and the ELF with the game's overrides. The dump then replaces all of guest memory.
    // Its messages are only shown with --verbose.
    std::fflush(stdout);
    const int savedOut = dup(STDOUT_FILENO), savedErr = dup(STDERR_FILENO);
    if (!options.verbose)
    {
        const int null = open(kNull, O_WRONLY);
        dup2(null, STDOUT_FILENO);
        dup2(null, STDERR_FILENO);
        close(null);
    }
    static PS2Runtime runtime;
    const bool ready = runtime.memory().initialize() && runtime.syncCoreSubsystems() && runtime.loadELF(options.elf);
    std::cout.flush();
    std::fflush(stdout);
    std::fflush(stderr);
    dup2(savedOut, STDOUT_FILENO);
    dup2(savedErr, STDERR_FILENO);
    close(savedOut);
    close(savedErr);
    if (!ready)
    {
        std::fprintf(stderr, "oracle: could not set up the runtime\n");
        return 2;
    }
    rc::installForOracle(runtime);

    std::vector<rc::Entry *> chosen, noSetup;
    const std::vector<std::string> only = split(options.only);
    for (rc::Entry *entry : rc::registeredEntries())
    {
        if (!only.empty() && std::find(only.begin(), only.end(), entry->name) == only.end())
            continue;
        (entry->randomiseArgs ? chosen : noSetup).push_back(entry);
    }
    for (const std::string &name : only)
    {
        const auto known = [&](const rc::Entry *entry) { return name == entry->name; };
        if (std::none_of(chosen.begin(), chosen.end(), known) && std::none_of(noSetup.begin(), noSetup.end(), known))
        {
            std::fprintf(stderr, "oracle: no registered function %s\n", name.c_str());
            return 2;
        }
    }

#ifdef _WIN32
    if (!childRange.empty())
    {
        size_t dump = 0, first = 0, last = 0;
        if (std::sscanf(childRange.c_str(), "%zu:%zu:%zu", &dump, &first, &last) != 3 || dump >= options.dumps.size() || last > chosen.size())
            return 2;
        Dump image;
        image.path = options.dumps[dump];
        runChildRange(chosen, first, last, runtime, options, image);
    }
#endif
    const std::filesystem::path logDir = std::filesystem::temp_directory_path() / ("rc_oracle." + std::to_string(getpid()));
    std::filesystem::create_directories(logDir);
    std::map<rc::Entry *, std::vector<std::pair<size_t, JobResult>>> results;

    // One queue of (dump, function) jobs. A child keeps the memory it was forked with, so the next dump is loaded as soon
    // as the last job of the previous one has started: a slow function does not hold up the dumps after it.
    struct Running
    {
        rc::Entry *entry;
        size_t dump;
        std::chrono::steady_clock::time_point started;
    };
    std::vector<std::string> labels;
    for (const std::string &path : options.dumps)
        labels.push_back(std::filesystem::path(path).stem().string());
#ifndef _WIN32
    std::map<pid_t, Running> running;
    const auto logFor = [&](const rc::Entry *entry, size_t dump)
    { return (logDir / (labels[dump] + "." + std::string(entry->name) + ".log")).string(); };
    [[maybe_unused]] size_t dumpIndex = 0, next = chosen.size(); // next == chosen.size(): load the next dump first
    bool loaded = false;
    for (;;)
    {
        while (running.size() < static_cast<size_t>(options.jobs))
        {
            if (next >= chosen.size())
            {
                if (loaded)
                    ++dumpIndex;
                if (dumpIndex >= options.dumps.size())
                    break;
                Dump dump;
                dump.path = options.dumps[dumpIndex];
                if (!loadDump(runtime, dump))
                    return 2;
                loaded = true;
                next = 0;
                if (options.verbose)
                    std::fprintf(stderr, "oracle: %s level %u frame %llu sp 0x%x gp 0x%x\n", labels[dumpIndex].c_str(), dump.header.level,
                                 (unsigned long long)dump.header.frame, getRegU32(&dump.context, 29), getRegU32(&dump.context, 28));
                std::fflush(stdout);
                std::fflush(stderr);
                if (chosen.empty())
                    continue;
            }
            rc::Entry *entry = chosen[next++];
            const pid_t pid = fork();
            if (pid == 0)
                runChild(*entry, runtime, options, logFor(entry, dumpIndex));
            if (pid < 0)
            {
                std::perror("fork");
                return 2;
            }
            running[pid] = {entry, dumpIndex, std::chrono::steady_clock::now()};
        }
        if (running.empty())
            break;
        int status = 0;
        const pid_t done = waitpid(-1, &status, 0);
        if (done < 0)
            break;
        const auto found = running.find(done);
        if (found == running.end())
            continue;
        const Running job = found->second;
        running.erase(found);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - job.started).count();
        const std::string log = readLog(logFor(job.entry, job.dump));
        results[job.entry].emplace_back(job.dump, parseResult(log, status, options.cases));
        results[job.entry].back().second.seconds = seconds;
        if (options.verbose)
            std::fprintf(stderr, "oracle: %s %s %.2f s\n", labels[job.dump].c_str(), job.entry->name, seconds);
        if (!std::getenv("RC_ORACLE_KEEP_LOGS"))
            std::filesystem::remove(logFor(job.entry, job.dump));
    }
#else
    // Threads that each start a child on the next group of functions; after a crash the rest of the group gets a new one.
    (void)sizeof(Running);
    constexpr size_t kGroup = 1; // each function in a fresh process, as fork gives it: some keep state on the host between inputs
    std::vector<std::vector<JobResult>> found(options.dumps.size(), std::vector<JobResult>(chosen.size()));
    std::atomic<size_t> nextGroup{0};
    const size_t groups = (chosen.size() + kGroup - 1) / kGroup;
    char self[MAX_PATH];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    const auto work = [&](int thread)
    {
        const std::string logPath = (logDir / ("child" + std::to_string(thread) + ".log")).string();
        for (size_t group; (group = nextGroup++) < groups * options.dumps.size();)
        {
            const size_t dump = group / groups, end = std::min(chosen.size(), (group % groups + 1) * kGroup);
            for (size_t first = (group % groups) * kGroup; first < end;)
            {
                std::string command = "\"" + std::string(self) + "\"";
                for (int i = 1; i < argc; ++i)
                    command += " \"" + std::string(argv[i]) + "\"";
                command += " --child " + std::to_string(dump) + ":" + std::to_string(first) + ":" + std::to_string(end);
                command += " --child-log \"" + logPath + "\"";
                STARTUPINFOA start{};
                start.cb = sizeof(start);
                PROCESS_INFORMATION process{};
                DWORD status = 2;
                if (CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process))
                {
                    WaitForSingleObject(process.hProcess, INFINITE);
                    GetExitCodeProcess(process.hProcess, &status);
                    CloseHandle(process.hProcess);
                    CloseHandle(process.hThread);
                }
                const std::string text = readLog(logPath);
                std::filesystem::remove(logPath);
                size_t reached = first;
                for (size_t at = text.find("@@START "); at != std::string::npos;)
                {
                    const size_t nextAt = text.find("@@START ", at + 1);
                    reached = std::strtoull(text.c_str() + at + 8, nullptr, 10);
                    const std::string part = text.substr(at, nextAt == std::string::npos ? std::string::npos : nextAt - at);
                    if (reached < end)
                        found[dump][reached] = parseResult(part, part.find("@@RESULT ") != std::string::npos ? 0 : static_cast<int>(status), options.cases);
                    at = nextAt;
                }
                first = reached + 1;
            }
        }
    };
    std::vector<std::thread> threads;
    for (int i = 0; i < options.jobs; ++i)
        threads.emplace_back(work, i);
    for (std::thread &thread : threads)
        thread.join();
    for (size_t dump = 0; dump < options.dumps.size(); ++dump)
        for (size_t i = 0; i < chosen.size(); ++i)
            results[chosen[i]].emplace_back(dump, found[dump][i]);
#endif
    if (std::getenv("RC_ORACLE_KEEP_LOGS")) // Each child's whole log, for looking into a failure.
        std::fprintf(stderr, "oracle: logs kept in %s\n", logDir.c_str());
    else
        std::filesystem::remove_all(logDir);

    // One line per function: ok with the inputs per dump, or the first problem.
    // Known artefacts still print their differences, as "known", but do not fail the run.
    std::map<std::string, std::string> known;
    if (!options.known.empty())
    {
        std::ifstream in(options.known);
        for (std::string line; std::getline(in, line);)
        {
            if (line.empty() || line[0] == '#')
                continue;
            const size_t space = line.find(' ');
            known[line.substr(0, space)] = space == std::string::npos ? "" : line.substr(space + 1);
        }
    }
    int ok = 0, failed = 0, skipped = 0, knownCount = 0;
    for (rc::Entry *entry : chosen)
    {
        auto &list = results[entry];
        std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        const auto worst = [&](Outcome outcome)
        {
            return std::find_if(list.begin(), list.end(), [&](const auto &item) { return item.second.outcome == outcome; });
        };
        if (const auto fail = worst(Outcome::Fail); fail != list.end())
        {
            const auto isKnown = known.find(entry->name);
            ++(isKnown != known.end() ? knownCount : failed);
            std::printf("%s %-40s %s: %s\n", isKnown != known.end() ? "known" : "FAIL ", entry->name, labels[fail->first].c_str(),
                        fail->second.detail.substr(0, isKnown != known.end() ? fail->second.detail.find('\n') : std::string::npos).c_str());
            if (isKnown != known.end())
            {
                std::printf("      (known: %s)\n", isKnown->second.c_str());
                continue;
            }
            for (const auto &[label, result] : list)
                if (&result != &fail->second && result.outcome == Outcome::Fail)
                    std::printf("     %-40s %s: %s\n", "", labels[label].c_str(), result.detail.substr(0, result.detail.find('\n')).c_str());
        }
        else if (const auto skip = worst(Outcome::Skip); skip != list.end())
        {
            ++skipped;
            std::printf("skip %-40s %s: %s\n", entry->name, labels[skip->first].c_str(), skip->second.detail.c_str());
        }
        else
        {
            ++ok;
            int total = 0;
            uint64_t faulted = 0;
            for (const auto &item : list)
                total += item.second.cases, faulted += item.second.faulted;
            std::printf("ok   %-40s %d inputs over %zu dump%s", entry->name, total, list.size(), list.size() == 1 ? "" : "s");
            if (faulted != 0u)
                std::printf(" (%llu redrawn: the original faulted)", (unsigned long long)faulted);
            std::printf("\n");
        }
    }
    if (options.digests)
        for (rc::Entry *entry : chosen)
            for (const auto &[label, result] : results[entry])
                if (result.outcome != Outcome::Skip)
                    std::printf("digest %s %s %d %016llx\n", labels[label].c_str(), entry->name, result.cases, (unsigned long long)result.digest);
    if (!noSetup.empty())
    {
        std::printf("no random setup (live checks only):");
        for (const rc::Entry *entry : noSetup)
            std::printf(" %s", entry->name);
        std::printf("\n");
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::printf("summary: %d ok, %d FAIL, %d known, %d skipped (cannot run offline), %zu without a setup; %zu dump%s, %.1f s\n", ok,
                failed, knownCount, skipped, noSetup.size(), options.dumps.size(), options.dumps.size() == 1 ? "" : "s", seconds);
    std::fflush(stdout);
    std::_Exit(failed != 0 ? 1 : 0);
}
