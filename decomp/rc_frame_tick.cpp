// Enhancement: logic on video-rate ticks while pictures are drawn faster (rc_frame_tick.h).
#include "rc_frame_tick.h"

#include "rc_decomp.h"
#include "rc_online.h"
#include "rc_realtime.h"
#include "rc_settings.h"
#include "rc_vfx_pace.h"
#include "runtime/ps2_test_clock.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace rc::frametick {

namespace {

using Clock = ps2x::testclock::Clock;

Owner g_owner = Owner::None;
std::atomic<uint32_t> g_normalPeriod{0}; // the video mode's vblank period, while the vblank runs at another rate
std::atomic<bool> g_fast{false};         // the vblank runs faster than the logic tick
constexpr uint32_t kLogicPeriodUs = 16683; // USA's video period (59.94 Hz): the logic tick in both versions (B0b)
// frametime (one clock per loop; beginPass steps it)
Owner g_ftOwner = Owner::None;
uint64_t g_ftLastUs = 0, g_ftFrames = 0;
Clock::time_point g_ftLastHost{};
float g_ftDt = 0.0f, g_ftMaxDt = 0.0f;
double g_ftSeconds = 0.0, g_ftSecondsLogged = 0.0;

// the tick clock
bool g_started = false, g_logic = true;
uint64_t g_lastTickUs = 0, g_nextTickUs = 0; // emulated time (vblanks x their period)
float g_blend = 1.0f;
uint64_t g_ticks = 0, g_passes = 0;

template <typename T>
T &at(uint32_t address) { return *static_cast<T *>(guest_host(address)); }

uint32_t currentPeriod() { return static_cast<uint32_t>(g_runtime->eeScheduler().vblankPeriod().count()); }

int logLevelValue()
{
    static const int level = [] { const char *v = std::getenv("RC_TICK_LOG"); return v && *v ? std::atoi(v) : 0; }();
    return level;
}

bool logEnabled() { return logLevelValue() > 0; }

} // namespace

uint32_t videoPeriodUs()
{
    const uint32_t normal = g_normalPeriod.load(std::memory_order_relaxed);
    return normal != 0u ? normal : currentPeriod();
}

uint32_t logicPeriodUs() { return realtime() ? kLogicPeriodUs : videoPeriodUs(); }

uint32_t raceHz()
{
    const uint32_t hz = static_cast<uint32_t>(settings::raceRefreshHz()); // Game Options > Graphics
    if (hz == 0u || 1000000u / hz >= logicPeriodUs())                    // not faster than the logic tick
        return 0u;
    return hz;
}

Owner owner() { return g_owner; }
bool fast() { return g_fast.load(std::memory_order_relaxed); }

namespace {

// The vblank at `period` (the video mode's own when they are equal); `fast`: faster than the logic tick.
void applyPeriod(uint32_t period, bool fast)
{
    const uint32_t video = videoPeriodUs();
    const bool wasFast = g_fast.load(std::memory_order_relaxed);
    if (currentPeriod() == period && wasFast == fast)
        return;
    g_normalPeriod.store(period == video ? 0u : video, std::memory_order_relaxed);
    g_runtime->eeScheduler().setVBlankPeriodMicroseconds(period);
    g_fast.store(fast, std::memory_order_relaxed);
    if (fast)
        resync();
    else
        g_logic = true;
    if (logEnabled())
    {
        static constexpr const char *kNames[] = {"none", "race", "front end", "track editor"};
        std::fprintf(stderr, "[tick] %s: vblank %u us, logic every %u us%s\n", kNames[static_cast<int>(g_owner)], period,
                     logicPeriodUs(), fast ? " (fast)" : "");
    }
}

} // namespace

void setFast(Owner owner, bool want)
{
    g_owner = owner;
    const uint32_t hz = want ? raceHz() : 0u;
    applyPeriod(hz != 0u ? 1000000u / hz : logicPeriodUs(), hz != 0u);
}

void leave()
{
    g_owner = Owner::None;
    applyPeriod(videoPeriodUs(), false);
}

void reapply()
{
    if (g_owner == Owner::Race)
        setFast(Owner::Race, true);
    // the front end re-evaluates its rate at every pass
}

void resync() { g_started = false; }

// The clock is the emulated vblank's: each pass starts at a vblank and its picture is shown at the next, so the
// vblanks counted (times their period) are exactly the times the pictures stand for. The vblank is paced to the host
// clock, so ticks keep real time.
bool beginPass(bool paused)
{
    static const int testSleepMs = [] { const char *v = std::getenv("RC_TEST_PASS_SLEEP_MS"); return v ? std::atoi(v) : 0; }();
    if (testSleepMs > 0 && g_owner != Owner::None)
        std::this_thread::sleep_for(std::chrono::milliseconds(testSleepMs));
    ++g_passes;
    randaudit::second();
    EeScheduler &scheduler = g_runtime->eeScheduler();
    const uint64_t vsync = scheduler.currentVSyncTick();
    static uint64_t lastVsync = 0;
    static uint64_t emulatedUs = 0;
    emulatedUs += (vsync - lastVsync) * currentPeriod();
    lastVsync = vsync;
    // frametime: the time since this loop's previous frame
    if (g_ftOwner != g_owner || g_ftFrames == 0)
    {
        g_ftOwner = g_owner;
        g_ftDt = 0.0f;
        g_ftSeconds = g_ftSecondsLogged = 0.0;
    }
    else
    {
        // The emulated vblanks stand for the picture's time while the game keeps up; when a pass takes longer than
        // they count (a slow machine: the vblank does not catch up), the host clock's time instead.
        const float emulated = static_cast<float>(emulatedUs - g_ftLastUs) * 1e-6f;
        const float host = std::chrono::duration<float>(Clock::now() - g_ftLastHost).count();
        const float elapsed = host > emulated + static_cast<float>(currentPeriod()) * 1e-6f ? host : emulated;
        g_ftDt = paused ? 0.0f : std::min(elapsed, frametime::kMaxDt);
    }
    g_ftLastUs = emulatedUs;
    g_ftLastHost = Clock::now();
    g_ftSeconds += g_ftDt;
    g_ftMaxDt = std::max(g_ftMaxDt, g_ftDt);
    ++g_ftFrames;
    if (online::on() && online::racing() && g_owner == Owner::Race && !paused) // the race waits for its players, and keeps the real time
    {
        g_logic = online::due();
        g_blend = online::blend();
        g_started = false;
        g_ticks += g_logic ? 1u : 0u;
        return g_logic;
    }
    if (!fast() || (g_owner == Owner::Race && !raceGating()))
    {
        g_logic = true;
        g_blend = 1.0f;
        g_started = false;
        ++g_ticks;
        return true;
    }
    const uint64_t period = logicPeriodUs();
    if (!g_started || emulatedUs >= g_nextTickUs)
    {
        if (!g_started || emulatedUs - g_nextTickUs > period) // the first pass, or passes stopped for longer than a tick
        {
            g_lastTickUs = emulatedUs;
            g_nextTickUs = emulatedUs + period;
        }
        else
        {
            g_lastTickUs = g_nextTickUs;
            g_nextTickUs += period;
        }
        g_started = true;
        g_logic = true;
        ++g_ticks;
    }
    else
        g_logic = false;
    g_blend = std::clamp(static_cast<float>(emulatedUs - g_lastTickUs) / static_cast<float>(period), 0.0f, 1.0f);
    return g_logic;
}

bool logicPass() { return g_logic; }
float blend() { return g_blend; }
int32_t sinceTickMs() { return g_logic && !online::on() ? 0 : static_cast<int32_t>(g_blend * static_cast<float>(logicPeriodUs()) * 1e-3f); }
uint64_t ticks() { return g_ticks; }
uint64_t passes() { return g_passes; }

bool raceGating()
{
    static const bool on = [] { const char *v = std::getenv("RC_FRAME_TICK"); return !(v && *v == '0'); }();
    return on;
}

bool videoFieldElapsed()
{
    static uint64_t elapsed = 0;
    const uint32_t normal = g_normalPeriod.load(std::memory_order_relaxed);
    if (normal == 0u || (g_owner == Owner::Race && !raceGating()))
    {
        elapsed = 0;
        return true;
    }
    elapsed += currentPeriod();
    if (elapsed < normal)
        return false;
    elapsed -= normal;
    if (elapsed >= normal)
        elapsed = 0;
    return true;
}

namespace {
uint64_t g_rainSteps = 0, g_glintSteps = 0;
uint64_t g_raceOrders = 0, g_tintAdds = 0, g_shimmerDraws = 0;
uint32_t g_tintTargetMax = 0, g_shimmerLast = 0;
uint64_t g_shimmerSteps = 0;
uint32_t g_framesBetweenTicks = 0; // passes between ticks drawn since Rdr_Init
}
void countRainStep() { ++g_rainSteps; }
void countGlintStep() { ++g_glintSteps; }
void countRaceOrder() { ++g_raceOrders; }
void countTintAdd() { ++g_tintAdds; }
void noteTintTarget(uint32_t maxByte) { g_tintTargetMax = std::max(g_tintTargetMax, maxByte); }
void countShimmerDraw(uint32_t clock)
{
    ++g_shimmerDraws;
    if (clock != g_shimmerLast)
        ++g_shimmerSteps;
    g_shimmerLast = clock;
}
int logLevel() { return logLevelValue(); }

void frameEnded()
{
    if (!g_logic)
        ++g_framesBetweenTicks;
}
void frameNumberReset() { g_framesBetweenTicks = 0; }

namespace {
uint32_t g_presentFrames = 0, g_presentLast = 0;
}
uint32_t presentTicks()
{
    if (!rc::realtime())
    {
        const uint32_t n = g_logic ? 1u : 0u;
        g_presentFrames += n;
        g_presentLast = n;
        return n;
    }
    static bool started = false;
    static uint64_t lastVsync = 0;
    static Clock::time_point lastHost{};
    static double part = 0.0;
    const uint64_t vsync = g_runtime->eeScheduler().currentVSyncTick();
    const auto now = Clock::now();
    uint32_t n = 1;
    if (started)
    {
        const double emulated = static_cast<double>(vsync - lastVsync) * currentPeriod() * 1e-6;
        const double host = std::chrono::duration<double>(now - lastHost).count();
        const double elapsed = host > emulated + currentPeriod() * 1e-6 ? host : emulated;
        part += std::min(elapsed, static_cast<double>(frametime::kMaxDt)) * (1e6 / kLogicPeriodUs);
        n = static_cast<uint32_t>(part);
        part -= n;
    }
    started = true;
    lastVsync = vsync;
    lastHost = now;
    g_presentFrames += n;
    g_presentLast = n;
    return n;
}
uint32_t presentLastTicks() { return g_presentLast; }
uint32_t presentFrameNumber() { return g_presentFrames; }
// During a pass between ticks frameNumber is already one on from the tick's, and that pass is not yet counted.
uint32_t tickFrameNumber(uint32_t frameNumber) { return frameNumber - g_framesBetweenTicks - (g_logic ? 0u : 1u); }

void logSecond()
{
    if (!logEnabled())
        return;
    static auto last = Clock::now();
    static uint64_t passes0 = 0, ticks0 = 0;
    static uint32_t tex0 = 0, vsync0 = 0, sec = 0;
    static int32_t fade0 = 0, vol0 = 0, user0 = 0;
    static uint64_t glint0 = 0, rain0 = 0, order0 = 0, tint0 = 0, shimmer0 = 0, shimmerSteps0 = 0;
    static uint32_t shimmerClock0 = 0;
    static uint64_t ftFrames0 = 0;
    const uint32_t shimmerClock = rc::realtime() ? g_presentFrames : tickFrameNumber(at<uint32_t>(sym::gRdr + 4u)); // the shield shimmer's clock
    const uint32_t tex = at<uint32_t>(sym::framecount);
    const uint32_t vsync = at<uint32_t>(sym::displayVarG + 0x64u); // uiVSyncInc
    const int32_t fade = at<int32_t>(sym::rcmusicVarG + 0x14u), vol = at<int32_t>(sym::rcmusicVarG + 0x18u), user = at<int32_t>(sym::rcmusicVarG + 0x20u);
    const auto now = Clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now.time_since_epoch()).count();
    // music fade start/end and volume changes, as they happen (the fade's length, a held slider's repeat)
    if ((fade != 0) != (fade0 != 0))
        std::fprintf(stderr, "[tick-ev] %.1f ms: music fade %s (fade %d, vol %d)\n", ms, fade != 0 ? "starts" : "ends", fade, vol);
    if (user != user0)
        std::fprintf(stderr, "[tick-ev] %.1f ms: music volume setting %d -> %d\n", ms, user0, user);
    fade0 = fade;
    vol0 = vol;
    user0 = user;
    if (now - last < std::chrono::seconds(1))
        return;
    const double s = std::chrono::duration<double>(now - last).count();
    const double glintSteps = (g_glintSteps - glint0) / s, rainSteps = (g_rainSteps - rain0) / s;
    vfxpace::logSecond(s); // pacing B2: the effects' pace counters
    glint0 = g_glintSteps;
    rain0 = g_rainSteps;
    std::fprintf(stderr, "[tick] %u: %.1f passes/s, %.1f ticks/s, animated-texture frames %.1f/s, vblank counter %.1f/s, glint steps %.1f/s, rain "
                 "steps %.1f/s, owner %d fast %d, race order %.1f/s, tint adds %.1f/s, tint target max %u, shimmer clock %.1f/s, shimmer "
                 "draws %.1f/s, shimmer steps %.1f/s, frametime %.3f s (largest %.1f ms, %.1f frames/s), animated textures %d\n", ++sec, (g_passes - passes0) / s, (g_ticks - ticks0) / s, (tex - tex0) / s, (vsync - vsync0) / s,
                 glintSteps, rainSteps, static_cast<int>(g_owner), fast() ? 1 : 0, (g_raceOrders - order0) / s, (g_tintAdds - tint0) / s,
                 g_tintTargetMax, static_cast<uint32_t>(shimmerClock - shimmerClock0) / s, (g_shimmerDraws - shimmer0) / s,
                 (g_shimmerSteps - shimmerSteps0) / s, g_ftSeconds - g_ftSecondsLogged, g_ftMaxDt * 1000.0f,
                 static_cast<double>(g_ftFrames - ftFrames0) / s, at<int32_t>(sym::gNumAnimTextures));
    ftFrames0 = g_ftFrames;
    g_ftSecondsLogged = g_ftSeconds;
    g_ftMaxDt = 0.0f;
    shimmerSteps0 = g_shimmerSteps;
    order0 = g_raceOrders;
    tint0 = g_tintAdds;
    shimmer0 = g_shimmerDraws;
    g_tintTargetMax = 0;
    shimmerClock0 = shimmerClock;
    last = now;
    passes0 = g_passes;
    ticks0 = g_ticks;
    tex0 = tex;
    vsync0 = vsync;
}

} // namespace rc::frametick

namespace rc::frametime {
float dt() { return frametick::g_ftDt; }
double seconds() { return frametick::g_ftSeconds; }
uint64_t frames() { return frametick::g_ftFrames; }
} // namespace rc::frametime

namespace rc::presenttime {

namespace {
bool g_have = false;          // a presentation time is held (the race loop has run a pass since it was reset)
double g_ms = 0.0;            // the presentation time (game ms)
int32_t g_game = 0;           // the pass's game time it was last updated with
double g_gameSum = 0.0, g_frameSum = 0.0; // the game clock's and the frame clock's recent advance (decaying sums)
bool g_active = false;
// gameRate(): the game clock's and the frame clock's recent advance, measured with or without Smooth motion
double g_rateGame = 0.0, g_rateFrame = 0.0;
int32_t g_rateLast = 0;
bool g_rateHave = false;

bool wanted()
{
    static const bool allowed = [] { const char *v = std::getenv("RC_PRESENT_TIME"); return !(v && *v == '0'); }();
    return allowed && rc::realtime() && rc::settings::smoothMotion();
}
} // namespace

void update(int32_t gameMs)
{
    const bool on = wanted();
    const double dtMs = static_cast<double>(frametime::dt()) * 1000.0;
    const double game = static_cast<double>(gameMs);
    if (rc::realtime() && g_rateHave && dtMs > 0.0)
    {
        const double keep = std::exp(-dtMs / 300.0);
        g_rateGame = g_rateGame * keep + std::max(0.0, game - static_cast<double>(g_rateLast));
        g_rateFrame = g_rateFrame * keep + dtMs;
    }
    g_rateLast = gameMs;
    g_rateHave = rc::realtime();
    if (!on || !g_have || !g_active || std::abs(game - g_ms) > kSnapMs || (dtMs <= 0.0 && gameMs != g_game))
    {
        // off, the first pass, switched on, a hitch or a loop's first frame (dt 0 while the game time moved): the game
        // time as it is, and the rate measured afresh
        g_ms = game;
        g_gameSum = g_frameSum = 0.0;
    }
    else if (dtMs > 0.0)
    {
        // the game clock's rate against the frame clock over the last ~0.3 s (1 above ~30 fps; below, game time slows)
        const double keep = std::exp(-dtMs / 300.0);
        g_gameSum = g_gameSum * keep + (game - static_cast<double>(g_game));
        g_frameSum = g_frameSum * keep + dtMs;
        const double rate = g_frameSum > 1.0 ? std::clamp(g_gameSum / g_frameSum, 0.0, 2.0) : 1.0;
        double next = g_ms + rate * dtMs;
        next += (game - next) * (1.0 - std::exp(-dtMs / 120.0)); // drift pulled back gently
        next = std::clamp(next, game - kLagMs, game + kLeadMs);
        g_ms = std::max(g_ms, next); // never backwards
    }
    // dt 0 with the game time unchanged (paused): held
    g_game = gameMs;
    g_have = true;
    g_active = on;
}

bool active() { return g_active; }
double ms() { return g_active ? g_ms : static_cast<double>(g_game); }

double gameRate() { return g_rateFrame > 1.0 ? std::clamp(g_rateGame / g_rateFrame, 0.0, 1.0) : 1.0; }

float factor(int32_t fromMs, int32_t periodMs)
{
    const double period = static_cast<double>(std::max<int32_t>(periodMs, 1));
    const float f = static_cast<float>((ms() - static_cast<double>(fromMs)) / period);
    return std::clamp(f, g_active ? -kBackShare : 0.0f, 1.0f);
}

} // namespace rc::presenttime
