// Enhancement: real-time pacing's switch and the presentation random source (rc_realtime.h).
#include "rc_realtime.h"

#include "rc_decomp.h"
#include "runtime/ps2_test_clock.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <map>
#include <mutex>
#include <tuple>

#ifdef _WIN32
#include <windows.h>
#endif

namespace rc {

int32 rand();                                      // ai.cpp
uint32 RandomGet();                                // math_core.cpp
uint16 RandomGetRange(uint16 lower, uint16 upper); // math_core.cpp
uint32 RandomGetND();
uint16 RandomGetNDRange(uint16 lower, uint16 upper);

bool comparedWithOriginal()
{
    const char *shadow = std::getenv("RC_SHADOW"), *fuzz = std::getenv("RC_SHADOW_FUZZ");
    return (shadow && *shadow && *shadow != '0') || (fuzz && *fuzz && *fuzz != '0');
}

bool raceIgnoresView()
{
    static const bool on = []
    {
        if (const char *v = std::getenv("RC_GROUND_UPDATES"); v && *v)
            return std::string_view(v) != "original";
        return !comparedWithOriginal();
    }();
    return on;
}

// Off by default under RC_SHADOW / RC_SHADOW_FUZZ (and the oracle): their comparisons expect the original draws.
bool realtime()
{
    static const bool on = []
    {
        if (const char *v = std::getenv("RC_REALTIME"); v && *v)
            return *v != '0';
        return !comparedWithOriginal();
    }();
    return on;
}

namespace {

uint32_t seedValue()
{
    if (const char *v = std::getenv("RC_PRAND_SEED"); v && *v)
        return static_cast<uint32_t>(std::strtoul(v, nullptr, 0));
    if (ps2x::testclock::on())
        return 1u;
    return static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
}

uint32_t &state()
{
    static uint32_t s = seedValue();
    return s;
}

// newlib's rand(): the same generator as the game's, on a state of its own
int32_t next()
{
    uint32_t &s = state();
    s = s * 0x41C64E6Du + 0x3039u;
    return static_cast<int32_t>(s & 0x7FFFFFFFu);
}

// RandomGetNDRange's scaling (math_core.cpp scaleRandom) of 16 random bits
uint16_t scaled(uint16_t lower, uint16_t upper)
{
    const uint32_t bits = static_cast<uint32_t>(next()) >> 15; // 16 bits
    const uint32_t span = static_cast<uint32_t>(upper) - static_cast<uint32_t>(lower);
    return static_cast<uint16_t>(((bits + 1u) * span >> 16) + lower);
}

} // namespace

// Each counts its caller for RC_RAND_AUDIT; with RC_REALTIME=0 the original it calls counts the same caller.
#define RC_PRAND_ENTER()                                                                                                     \
    const void *caller = __builtin_return_address(0);                                                                       \
    if (randaudit::enabled())                                                                                               \
    {                                                                                                                       \
        if (realtime())                                                                                                     \
            randaudit::note(randaudit::Stream::Prand, caller);                                                              \
        else                                                                                                                \
            randaudit::setCaller(caller);                                                                                   \
    }

int32_t prand()
{
    RC_PRAND_ENTER();
    return realtime() ? next() : rand();
}

int32_t prand15()
{
    RC_PRAND_ENTER();
    return (realtime() ? next() : rand()) >> 15;
}

uint32_t prandND()
{
    RC_PRAND_ENTER();
    if (!realtime())
        return RandomGetND();
    return (static_cast<uint32_t>(next()) << 1) ^ static_cast<uint32_t>(next());
}

uint16_t prandNDRange(uint16_t lower, uint16_t upper)
{
    RC_PRAND_ENTER();
    return realtime() ? scaled(lower, upper) : RandomGetNDRange(lower, upper);
}

uint16_t prandRange(uint16_t lower, uint16_t upper)
{
    RC_PRAND_ENTER();
    return realtime() ? scaled(lower, upper) : RandomGetRange(lower, upper);
}

#undef RC_PRAND_ENTER

namespace randaudit {

namespace {

struct Key
{
    Stream stream;
    uintptr_t host;
    uint32_t guestRa;
    bool operator<(const Key &o) const { return std::tie(stream, host, guestRa) < std::tie(o.stream, o.host, o.guestRa); }
};

std::mutex g_mutex;
std::map<Key, uint64_t> g_counts;
thread_local const void *t_caller = nullptr;

uintptr_t imageBase()
{
#ifdef _WIN32
    static const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    return base;
#else
    return 0;
#endif
}

constexpr const char *kNames[] = {"rand", "RandomGet", "RandomGetND", "prand"};

} // namespace

bool enabled()
{
    static const bool on = [] { const char *v = std::getenv("RC_RAND_AUDIT"); return v && *v && *v != '0'; }();
    return on;
}

void setCaller(const void *hostCaller) { t_caller = hostCaller; }

void note(Stream stream, const void *hostCaller)
{
    if (t_caller != nullptr)
    {
        hostCaller = t_caller;
        t_caller = nullptr;
    }
    // A call from guest code comes through its Thunk: the guest's $ra names the caller then (ignored otherwise).
    const uint32_t ra = getRegU32(&g_runtime->eeScheduler().runningContext(), 31);
    std::lock_guard<std::mutex> lock(g_mutex);
    ++g_counts[Key{stream, reinterpret_cast<uintptr_t>(hostCaller) - imageBase(), ra}];
}

void second()
{
    if (!enabled())
        return;
    using Clock = std::chrono::steady_clock;
    static auto last = Clock::now();
    static uint32_t sec = 0, game0 = 0;
    const auto now = Clock::now();
    if (now - last < std::chrono::seconds(1))
        return;
    last = now;
    const uint32_t game = *static_cast<uint32_t *>(guest_host(sym::mainVarG + 0x1cu)); // the loops' game time (main.cpp gameTime())
    std::map<Key, uint64_t> counts;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        counts.swap(g_counts);
    }
    ++sec;
    std::fprintf(stderr, "[rand-audit-sec] %u game %u ms %d\n", sec, game, static_cast<int32_t>(game - game0));
    for (const auto &[key, n] : counts)
        std::fprintf(stderr, "[rand-audit] %u %s 0x%llx 0x%08x %llu\n", sec, kNames[static_cast<int>(key.stream)],
                     static_cast<unsigned long long>(key.host), key.guestRa, static_cast<unsigned long long>(n));
    game0 = game;
}

} // namespace randaudit

} // namespace rc
