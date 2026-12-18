// Enhancement: the effects' pace in real time (rc_vfx_pace.h, pacing B2).
#include "rc_vfx_pace.h"

#include "rc_decomp.h"
#include "rc_frame_tick.h"
#include "rc_realtime.h"
#include "rc_settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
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
    // the frame's even presentation time when active (rc_frame_tick.h, presenttime), else its game time as before
    const float phase = presenttime::active() ? static_cast<float>((presenttime::ms() - static_cast<double>(ran)) / kHandlerMs)
                                              : static_cast<float>(gameTimeNow() - ran) / kHandlerMs;
    return std::clamp(phase, 0.0f, 1.0f);
}

} // namespace

bool on() { return rc::realtime(); }

uint32_t view() { return *static_cast<uint32_t *>(guest_host(sym::mainVarG + 0x378u)) != 0u ? 1u : 0u; }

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
int32_t handlerTime() { return g_handlerTime; }
float tsfxPhase() { return phaseAfter(g_tsfxTime, g_tsfxRan); }

namespace {
struct Projectile
{
    int16_t before[3], after[3], saved[3];
    float beforeExact[3], afterExact[3], rest[3];
    int32_t runTime;
    bool drawn;
};
std::unordered_map<uint32_t, Projectile> g_projectiles;
}

void projectileRan(uint32_t vfx, const int16_t before[3], int32_t runTime, const float exact[3])
{
    if (vfx == 0u)
        return;
    Projectile &p = g_projectiles[vfx];
    // the run before's own position, if this run began from it
    const bool follows = std::memcmp(p.after, before, sizeof p.after) == 0;
    for (int k = 0; k < 3; ++k)
        p.beforeExact[k] = follows ? p.afterExact[k] : before[k];
    std::memcpy(p.before, before, sizeof p.before);
    std::memcpy(p.after, guest_host(vfx + 0x14u), sizeof p.after);
    for (int k = 0; k < 3; ++k)
        p.afterExact[k] = exactpos::on() && std::fabs(exact[k] - p.after[k]) < 1.0f ? exact[k] : p.after[k];
    p.runTime = runTime;
    p.drawn = false;
}

exactpos::Vec3 projectileRest(uint32_t vfx)
{
    const auto it = g_projectiles.find(vfx);
    if (!exactpos::on() || it == g_projectiles.end() || !it->second.drawn)
        return {};
    return {it->second.rest[0], it->second.rest[1], it->second.rest[2]};
}

void projectileGone(uint32_t vfx) { g_projectiles.erase(vfx); }

void projectilesDraw()
{
    const bool blend = on() && rc::settings::smoothMotion();
    const bool trace = tracing("projectile");
    const int32_t now = gameTimeNow();
    for (auto it = g_projectiles.begin(); it != g_projectiles.end();)
    {
        Projectile &p = it->second;
        int16_t *pos = static_cast<int16_t *>(guest_host(it->first + 0x14u));
        // a weapon that stopped running (removed without WeaponProcess seeing it end), or an effect reusing the place
        if (now - p.runTime > 100 || std::memcmp(pos, p.after, sizeof p.after) != 0)
        {
            it = g_projectiles.erase(it);
            continue;
        }
        if (blend)
        {
            // the even presentation time when active (rc_frame_tick.h): as the cars, a little before the run drawn
            // that far back along it
            const float t = presenttime::active() ? presenttime::factor(p.runTime, static_cast<int32_t>(kHandlerMs))
                                                  : std::clamp(static_cast<float>(now - p.runTime) / kHandlerMs, 0.0f, 1.0f);
            int32_t d2 = 0;
            for (int k = 0; k < 3; ++k)
                d2 += (p.after[k] - p.before[k]) * (p.after[k] - p.before[k]);
            if (d2 <= 1000 * 1000) // a jump (a respawn of the effect's hook) is drawn where it is
            {
                std::memcpy(p.saved, pos, sizeof p.saved);
                for (int k = 0; k < 3; ++k)
                {
                    pos[k] = static_cast<int16_t>(p.before[k] + std::lround((p.after[k] - p.before[k]) * t));
                    p.rest[k] = p.beforeExact[k] + (p.afterExact[k] - p.beforeExact[k]) * t - pos[k];
                }
                p.drawn = true;
            }
        }
        if (trace)
        {
            const exactpos::Vec3 rest = projectileRest(it->first);
            vfxpace::trace("projectile", it->first, pos[0] + rest.x, pos[1] + rest.y, pos[2] + rest.z, static_cast<float>(now - p.runTime));
        }
        ++it;
    }
}

void projectilesRestore()
{
    for (auto &[vfx, p] : g_projectiles)
        if (p.drawn)
        {
            std::memcpy(guest_host(vfx + 0x14u), p.saved, sizeof p.saved);
            p.drawn = false;
        }
}

namespace {
struct Value
{
    int32_t before, after, runTime;
};
std::unordered_map<uint32_t, Value> g_values;

// The blend factor of a run made at runTime for this frame (as the projectiles'), or false when not blending.
bool runFactor(int32_t runTime, float &t)
{
    if (!on() || !rc::settings::smoothMotion())
        return false;
    const int32_t now = gameTimeNow();
    if (now - runTime > 100 || now - runTime < -100)
        return false;
    t = presenttime::active() ? presenttime::factor(runTime, static_cast<int32_t>(kHandlerMs))
                              : std::clamp(static_cast<float>(now - runTime) / kHandlerMs, 0.0f, 1.0f);
    return true;
}
} // namespace

void valueRan(uint32_t key, int32_t before, int32_t after, int32_t runTime)
{
    if (!on())
        return;
    if (g_values.size() > 4096) // weapons come and go at reused addresses; stale entries only cost a lookup
        g_values.clear();
    g_values[key] = Value{before, after, runTime};
}

int32_t valueDrawn(uint32_t key, int32_t stored, bool wrap16, int32_t maxJump)
{
    if (g_values.empty())
        return stored;
    const auto it = g_values.find(key);
    if (it == g_values.end())
        return stored;
    const Value v = it->second;
    float t = 0.0f;
    const bool same = wrap16 ? static_cast<uint16_t>(v.after) == static_cast<uint16_t>(stored) : v.after == stored;
    if (!same || !runFactor(v.runTime, t))
    {
        if (!same || gameTimeNow() - v.runTime > 100)
            g_values.erase(it);
        return stored;
    }
    const int64_t d = wrap16 ? static_cast<int64_t>(static_cast<int16_t>(static_cast<uint16_t>(v.after - v.before)))
                             : static_cast<int64_t>(v.after) - static_cast<int64_t>(v.before);
    if (d > maxJump || -d > maxJump) // a jump (a reset, a respawn) is drawn where it is
        return stored;
    // drawn from the run's end back towards its start: (1 - t) of the run left to go
    const int32_t drawn = static_cast<int32_t>(static_cast<int64_t>(stored) - std::llround(static_cast<double>(d) * (1.0 - t)));
    if (tracing("wblend"))
        trace("wblend", key, static_cast<float>(stored), static_cast<float>(drawn), t, static_cast<float>(gameTimeNow() - v.runTime));
    return wrap16 ? static_cast<int32_t>(static_cast<uint16_t>(drawn)) : drawn;
}

namespace {
struct Aerial
{
    float before[24], after[24], drawn[24];
    int32_t runTime;
    bool blend;
    uint64_t pass; // the frame (frametick::passes()) `drawn` was made for
};
std::unordered_map<uint32_t, Aerial> g_aerials;
} // namespace

void aerialRan(uint32_t aerial, const float before[24], int32_t runTime)
{
    if (!on() || aerial == 0u)
        return;
    if (g_aerials.size() > 64) // one a car; effects reused at other addresses only cost a lookup until then
        g_aerials.clear();
    Aerial &a = g_aerials[aerial];
    // a first run (no record, or the stored offsets are not the last run's: a new effect here) is not blended
    a.blend = a.runTime != 0 && std::memcmp(a.after, before, sizeof a.after) == 0;
    std::memcpy(a.before, before, sizeof a.before);
    std::memcpy(a.after, guest_host(aerial + 0x40u), sizeof a.after);
    a.runTime = runTime;
    a.pass = ~0ull;
}

const float *aerialDrawn(uint32_t aerial)
{
    if (g_aerials.empty() || aerial == 0u)
        return nullptr;
    const auto it = g_aerials.find(aerial);
    if (it == g_aerials.end())
        return nullptr;
    Aerial &a = it->second;
    if (std::memcmp(a.after, guest_host(aerial + 0x40u), sizeof a.after) != 0)
    {
        g_aerials.erase(it); // the effect is gone, or something else moved it
        return nullptr;
    }
    float t = 0.0f;
    if (!a.blend || !runFactor(a.runTime, t))
        return nullptr;
    const uint64_t pass = frametick::passes();
    if (a.pass != pass)
    {
        // drawn from the run's end back towards its start: (1 - t) of the run left to go (as valueDrawn)
        for (int i = 0; i < 24; ++i)
        {
            const float d = a.after[i] - a.before[i];
            if (d > 200.0f || d < -200.0f) // a jump (the reset after a crash) is drawn where it is
                return nullptr;
            a.drawn[i] = (i & 3) == 3 ? a.after[i] : a.after[i] - d * (1.0f - t);
        }
        a.pass = pass;
        if (tracing("aerial"))
            trace("aerial", aerial, a.drawn[20], a.drawn[22], a.after[20], a.after[22]); // the tip as drawn and as stored
    }
    return a.drawn;
}

void aerialSection(uint32_t aerial, int32_t n, float out[3])
{
    const float *d = aerialDrawn(aerial);
    const float *src = d ? d + 4 * n : static_cast<const float *>(guest_host(aerial + 0x40u + 0x10u * static_cast<uint32_t>(n)));
    out[0] = src[0];
    out[1] = src[1];
    out[2] = src[2];
}

void note(Kind kind, uint32_t amount)
{
    if (frametick::logLevel() > 0)
        g_counts[static_cast<size_t>(kind)] += amount;
}

void logSecond(double seconds)
{
    static const char *const names[] = {"rocket-smoke-spin", "bomb-spin", "glow-steps", "route-steps", "flash-steps", "rocket-car-puffs",
                                        "glint-age", "glint-starts", "rain-steps", "rain-starts", "hop-rolls", "glint-clock"};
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
    if (!want)
        return false;
    if (std::strcmp(want, "all") == 0)
        return true;
    // a comma-separated list (pacing B3): any item contained in the name
    for (const char *item = want; *item;)
    {
        const char *end = std::strchr(item, ',');
        const size_t len = end ? static_cast<size_t>(end - item) : std::strlen(item);
        if (len != 0 && std::string_view(name).find(std::string_view(item, len)) != std::string_view::npos)
            return true;
        if (!end)
            break;
        item = end + 1;
    }
    return false;
}

void trace(const char *name, uint32_t id, float a, float b, float c, float d)
{
    if (!tracing(name))
        return;
    std::fprintf(stderr, "[vfx-trace] %s %d %.4f %08x %.3f %.3f %.3f %.3f\n", name, gameTimeNow(), frametime::seconds(), id, a, b, c, d);
}

} // namespace rc::vfxpace
