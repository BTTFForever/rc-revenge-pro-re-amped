// Enhancement: sound fades, engine pitch slides and controller timers in real time (rc_sound_pace.h, pacing B5).
#include "rc_sound_pace.h"

#include "rc_decomp.h"
#include "rc_realtime.h"
#include "runtime/ps2_test_clock.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rc::soundpace {

namespace {

using HostClock = ps2x::testclock::Clock;

constexpr double kGapSeconds = 0.5; // a longer gap between calls (a load, a stall) restarts the clock
constexpr uint32_t kMaxTicks = 30;  // half a second of ticks at most in one call

struct Clock
{
    bool have = false;
    double last = 0.0; // seconds (host) or game ms
    double acc = 0.0;  // ticks owed (+) or run ahead (-)
};
Clock g_host[static_cast<size_t>(Item::Count)];
Clock g_game[static_cast<size_t>(GameItem::Count)];
uint32_t g_steps = 1, g_engineSteps = 1;

double hostSeconds()
{
    static const HostClock::time_point start = HostClock::now();
    return std::chrono::duration<double>(HostClock::now() - start).count();
}

// The ticks a call stands for: the elapsed ticks rounded, at least 1 (a call on each logic tick is one tick, so at 60
// frames a second or more nothing changes, and timing jitter of under half a tick never adds a step); the remainder is
// kept, within -0.5..1.5 ticks, so a frame rate below 60 runs the original's count per second.
uint32_t step(Clock &c, double now, double ticksPerUnit, double gapUnits)
{
    if (!on())
        return 1;
    const double elapsed = c.have ? now - c.last : 0.0;
    c.last = now;
    c.have = true;
    if (elapsed < 0.0 || elapsed > gapUnits)
    {
        c.acc = 0.0;
        return 1;
    }
    c.acc += elapsed * ticksPerUnit;
    const double rounded = std::floor(c.acc + 0.5);
    const uint32_t n = std::min<uint32_t>(kMaxTicks, rounded < 1.0 ? 1u : static_cast<uint32_t>(rounded));
    c.acc = std::clamp(c.acc - n, -0.5, 1.5);
    return n;
}

} // namespace

bool on()
{
    // RC_SOUND_PACE=0 (a test aid): B5 alone off, the rest of real time on.
    static const bool enabled = [] { const char *v = std::getenv("RC_SOUND_PACE"); return !(v && *v == '0'); }();
    return enabled && rc::realtime();
}

uint32_t take(Item item)
{
    const uint32_t n = step(g_host[static_cast<size_t>(item)], hostSeconds(), kTickHz, kGapSeconds);
    if (logOn())
    {
        if (n > 1)
            log("take", static_cast<int32_t>(item), static_cast<int32_t>(n));
        // once a second of calls: the ticks and calls of each item ("rate <item> <ticks> <calls> <ms>")
        struct Rate
        {
            double start = -1.0;
            uint32_t ticks = 0, calls = 0;
        };
        static Rate rates[static_cast<size_t>(Item::Count)];
        Rate &r = rates[static_cast<size_t>(item)];
        const double now = hostSeconds();
        if (r.start < 0.0 || now - r.start > 2.0)
            r = Rate{now, 0, 0};
        r.ticks += n;
        ++r.calls;
        if (now - r.start >= 1.0)
        {
            log("rate", static_cast<int32_t>(item), static_cast<int32_t>(r.ticks), static_cast<int32_t>(r.calls));
            r = Rate{now, 0, 0};
        }
    }
    return n;
}

namespace {
void (*g_leadSink)(uint32_t) = nullptr;
}

void setLeadSink(void (*sink)(uint32_t samples)) { g_leadSink = sink; }

void lead(uint32_t k)
{
    // RC_SOUND_LEAD=0 (a test aid): the ticks' writes at once, as before 0.5.
    static const bool leadOn = [] { const char *v = std::getenv("RC_SOUND_LEAD"); return !(v && *v == '0'); }();
    if (g_leadSink != nullptr && leadOn && on())
        g_leadSink(static_cast<uint32_t>(std::lround(k * 48000.0 / kTickHz)));
}

void leadEnd()
{
    if (g_leadSink != nullptr)
        g_leadSink(0u);
}

uint32_t takeGame(GameItem item)
{
    const int32_t gameMs = *static_cast<int32_t *>(guest_host(sym::mainVarG + 0x1cu)); // mainVarG.time
    const uint32_t n = step(g_game[static_cast<size_t>(item)], static_cast<double>(gameMs), kTickHz / 1000.0, kGapSeconds * 1000.0);
    if (logOn() && n > 1)
        log("take-game", static_cast<int32_t>(item), static_cast<int32_t>(n), gameMs);
    return n;
}

uint32_t steps() { return g_steps; }
Steps::Steps(uint32_t n) : saved(g_steps) { g_steps = std::max(1u, n); }
Steps::~Steps() { g_steps = saved; }

uint32_t engineSteps() { return g_engineSteps; }
EngineSteps::EngineSteps(uint32_t n) : saved(g_engineSteps) { g_engineSteps = std::max(1u, n); }
EngineSteps::~EngineSteps() { g_engineSteps = saved; }

bool logOn()
{
    static const bool enabled = [] { const char *v = std::getenv("RC_SOUND_PACE_LOG"); return v && *v && *v != '0'; }();
    return enabled;
}

void log(const char *what, int32_t a, int32_t b, int32_t c)
{
    std::fprintf(stderr, "[snd-pace] %.2f %s %d %d %d\n", hostSeconds() * 1000.0, what, a, b, c);
}

} // namespace rc::soundpace
