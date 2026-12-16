// Enhancement: the menus' and the front end's per-tick counters in time (rc_ui_pace.h, pacing B4).
#include "rc_ui_pace.h"

#include "rc_realtime.h"
#include "runtime/ps2_test_clock.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rc::uipace {

namespace {

using HostClock = ps2x::testclock::Clock;

constexpr double kGapSeconds = 0.5; // a longer gap between passes (a load, a stall) restarts the clock
constexpr uint32_t kMaxTicks = 6;   // the 100 ms clamp's worth (rc::frametime::kMaxDt) at most in one pass

struct Clock
{
    bool have = false;
    double last = 0.0;
    double acc = 0.0; // ticks owed (+) or run ahead (-)
};
Clock g_clock[static_cast<size_t>(Loop::Count)];
uint32_t g_ticks = 1;

double hostSeconds()
{
    static const HostClock::time_point start = HostClock::now();
    return std::chrono::duration<double>(HostClock::now() - start).count();
}

} // namespace

bool on() { return rc::realtime(); }

uint32_t begin(Loop loop)
{
    if (!on())
        return g_ticks = 1;
    Clock &c = g_clock[static_cast<size_t>(loop)];
    const double now = hostSeconds();
    const double elapsed = c.have ? now - c.last : 0.0;
    c.last = now;
    c.have = true;
    if (elapsed <= 0.0 || elapsed > kGapSeconds)
    {
        c.acc = 0.0;
        return g_ticks = 1;
    }
    // The elapsed ticks rounded, at least 1: a pass on each logic tick is one tick, so at 60 frames a second or more
    // nothing changes and jitter of under half a tick never adds a step; the remainder is kept within -0.5..1.5.
    c.acc += elapsed * kTickHz;
    const double rounded = std::floor(c.acc + 0.5);
    const uint32_t n = std::min<uint32_t>(kMaxTicks, rounded < 1.0 ? 1u : static_cast<uint32_t>(rounded));
    c.acc = std::clamp(c.acc - n, -0.5, 1.5);
    if (logOn() && n > 1)
        log("take", static_cast<int32_t>(loop), static_cast<int32_t>(n));
    return g_ticks = n;
}

uint32_t ticks() { return g_ticks; }

Pass::~Pass() { g_ticks = 1; }

void restart(Loop loop) { g_clock[static_cast<size_t>(loop)].have = false; }

bool logOn()
{
    static const bool enabled = [] { const char *v = std::getenv("RC_UI_PACE_LOG"); return v && *v && *v != '0'; }();
    return enabled;
}

void log(const char *what, int32_t a, int32_t b, int32_t c)
{
    std::fprintf(stderr, "[ui-pace] %.2f %s %d %d %d\n", hostSeconds() * 1000.0, what, a, b, c);
}

} // namespace rc::uipace
