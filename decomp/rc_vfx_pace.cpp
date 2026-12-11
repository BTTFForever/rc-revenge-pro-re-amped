// Enhancement: the effects' pace in real time (rc_vfx_pace.h, pacing B2).
#include "rc_vfx_pace.h"

#include "rc_decomp.h"
#include "rc_frame_tick.h"
#include "rc_realtime.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace rc::vfxpace {

namespace {

struct Clock
{
    uint64_t pass = ~0ull; // the frame (frametick::passes()) it was last stepped in
    double ticks = 0.0;    // the sub-clock's ticks, whole and part
    uint32_t whole = 0;    // the whole ticks this frame gave (for a repeat call)
};
std::unordered_map<uint64_t, Clock> g_clocks;

inline uint64_t keyOf(uint32_t key, uint32_t slot) { return (static_cast<uint64_t>(slot) << 32) | key; }

Clock &clockFor(uint32_t key, uint32_t slot)
{
    // Effects come and go at reused addresses; an old entry only carries a part tick. Keep the table small.
    if (g_clocks.size() > 8192)
        g_clocks.clear();
    return g_clocks[keyOf(key, slot)];
}

int32_t g_handlerTime = 0, g_tsfxTime = 0; // the last runs' scheduled game times
bool g_handlerRan = false, g_tsfxRan = false;

double g_counts[static_cast<size_t>(Kind::Count)] = {};

inline int32_t gameTimeNow() { return *static_cast<int32_t *>(guest_host(sym::mainVarG + 0x1cu)); } // mainVarG.time, the pass's game time

float phaseAfter(int32_t ran, bool any)
{
    if (!on() || !any)
        return 0.0f;
    const float phase = static_cast<float>(gameTimeNow() - ran) / kHandlerMs;
    return std::clamp(phase, 0.0f, 1.0f);
}

} // namespace

bool on() { return rc::realtime(); }

uint32_t ticks(uint32_t key, uint32_t slot)
{
    if (!on())
        return frametick::logicPass() ? 1u : 0u;
    Clock &c = clockFor(key, slot);
    const uint64_t pass = frametick::passes();
    if (c.pass == pass)
        return 0;
    if (c.pass == ~0ull)
        c.ticks = 0.0;
    c.pass = pass;
    c.ticks += static_cast<double>(frametime::dt()) * kTickHz;
    c.whole = static_cast<uint32_t>(c.ticks);
    c.ticks -= c.whole;
    return c.whole;
}

float between(uint32_t key, uint32_t slot)
{
    if (!on())
        return 0.0f;
    const auto it = g_clocks.find(keyOf(key, slot));
    return it == g_clocks.end() ? 0.0f : static_cast<float>(it->second.ticks);
}

float frameDt(uint32_t key, uint32_t slot)
{
    if (!on())
        return frametick::logicPass() ? 1.0f / 60.0f : 0.0f;
    Clock &c = clockFor(key, slot);
    const uint64_t pass = frametick::passes();
    if (c.pass == pass)
        return 0.0f;
    c.pass = pass;
    return frametime::dt();
}

void handlerRan(int32_t scheduledTime)
{
    g_handlerTime = scheduledTime;
    g_handlerRan = true;
}
void tsfxRan(int32_t scheduledTime)
{
    g_tsfxTime = scheduledTime;
    g_tsfxRan = true;
}
float handlerPhase() { return phaseAfter(g_handlerTime, g_handlerRan); }
float tsfxPhase() { return phaseAfter(g_tsfxTime, g_tsfxRan); }

void note(Kind kind, uint32_t amount)
{
    if (frametick::logLevel() > 0)
        g_counts[static_cast<size_t>(kind)] += amount;
}

void logSecond(double seconds)
{
    static const char *const names[] = {"rocket-smoke-spin", "bomb-spin", "glow-steps", "route-steps", "flash-steps", "rocket-car-puffs",
                                        "glint-age", "glint-starts", "rain-steps", "rain-starts", "hop-rolls"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Kind::Count));
    char line[512];
    int n = std::snprintf(line, sizeof line, "[vfx-pace] %.3f s:", seconds);
    for (size_t k = 0; k < static_cast<size_t>(Kind::Count) && n > 0 && n < static_cast<int>(sizeof line); ++k)
    {
        if (g_counts[k] != 0.0)
            n += std::snprintf(line + n, sizeof line - n, " %s %.1f/s", names[k], g_counts[k] / seconds);
        g_counts[k] = 0.0;
    }
    std::fprintf(stderr, "%s\n", line);
}

bool tracing(const char *name)
{
    static const char *const want = []() -> const char *
    {
        const char *v = std::getenv("RC_VFX_TRACE");
        return v && *v && *v != '0' ? v : nullptr;
    }();
    return want && (std::strcmp(want, "all") == 0 || std::strstr(name, want) != nullptr);
}

void trace(const char *name, uint32_t id, float a, float b, float c, float d)
{
    if (!tracing(name))
        return;
    std::fprintf(stderr, "[vfx-trace] %s %d %.4f %08x %.3f %.3f %.3f %.3f\n", name, gameTimeNow(), frametime::seconds(), id, a, b, c, d);
}

} // namespace rc::vfxpace
