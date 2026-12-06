// RC: the controller effects' shared state (runtime/ps2_padfx.h). The game thread writes each port's light; the window
// thread composes it when it sends (ps2_host_gamepad.cpp). One small mutex: a light is several values that must be read
// together (a flash's colour, start and length), and both sides touch it about once a frame. The rumble pulses have a
// mutex of their own (the game thread asks, the window thread plays the waiting ones and reads the running one).
#include "runtime/ps2_padfx.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace ps2_padfx
{
    namespace
    {
        struct Light
        {
            bool set = false;
            uint32_t base = 0;
            unsigned mode = 0;
            const char *reason = "";
            uint32_t flashRgb = 0, flashMs = 0;
            int flashRepeats = 0;
            uint64_t flashStart = 0;
            const char *flashReason = "";
            uint32_t strobeRgb = 0;
            uint64_t strobeEnd = 0;
            const char *strobeReason = "";
        };
        std::mutex g_mutex;
        Light g_lights[kPorts];
        std::atomic<bool> g_enabled{true};

        // A rumble pulse: as asked (lo + hi decide which of two pulses wins) and as sent (shaped).
        struct Pulse
        {
            float askLo = 0, askHi = 0, lo = 0, hi = 0;
            uint64_t end = 0;        // nowMs when it stops (0: none)
            uint32_t ms = 0;
            uint64_t due = 0;        // a waiting pulse: when it plays (0: the slot is free)
            bool raw = false;
            const char *reason = "";
        };
        struct Rumble
        {
            Pulse running;
            Pulse waiting[4];
            const char *logReason = ""; // RC_PADFX_LOG: the last request logged, when, and how many left out since
            uint64_t logAt = 0;
            int logSkipped = 0;
        };
        std::mutex g_rumbleMutex; // apart from the light's: pulses come from the menus' hooks too
        Rumble g_rumbles[kPorts];
        std::atomic<int> g_strength{100};

        // The triggers: under the light's mutex (two effects and a reason, read together).
        struct TriggerState
        {
            bool set = false;
            Triggers t;
        };
        TriggerState g_triggers[kPorts];
        // Off until the game has read its settings (its first frame), so a controller is not sent an effect report
        // by a game whose Trigger effects setting is off.
        std::atomic<bool> g_triggersEnabled{false};

        bool logOn()
        {
            static const bool on = [] { const char *v = std::getenv("RC_PADFX_LOG"); return v && *v && *v != '0'; }();
            return on;
        }

        // Motor Mash's skip and shaping rules (tools/mmcda/pad.h, the pad thread's rumble): a weaker request than the
        // pulse still running is dropped; otherwise it replaces it. Called with g_rumbleMutex held.
        void play(int port, Pulse p, uint64_t now)
        {
            Rumble &r = g_rumbles[port];
            const bool skip = r.running.end > now && r.running.askLo + r.running.askHi > p.askLo + p.askHi;
            if (logOn())
            {
                // A stream of surface pulses would fill the log: one line per reason every 250 ms, with a count.
                if (p.reason == r.logReason && now - r.logAt < 250)
                    ++r.logSkipped;
                else
                {
                    std::fprintf(stderr, "[padfx] port %d rumble lo %.3f hi %.3f %u ms (%s)%s", port + 1, p.askLo,
                                 p.askHi, p.ms, p.reason, skip ? ", dropped: a stronger one runs" : "");
                    if (r.logSkipped)
                        std::fprintf(stderr, " after %d unlogged", r.logSkipped);
                    std::fprintf(stderr, "\n");
                    r.logReason = p.reason;
                    r.logAt = now;
                    r.logSkipped = 0;
                }
            }
            if (skip)
                return;
            float lo = p.askLo, hi = p.askHi;
            if (!p.raw)
            {
                // One profile for every pad (Motor Mash's): the light side lifted and, for events, never under 75%
                // of the heavy side (the DualSense's right motor is weak), and everything a little stronger.
                hi *= 1.6f;
                if (lo >= 0.1f && hi < lo * 0.75f)
                    hi = lo * 0.75f;
                lo *= 1.15f;
                hi *= 1.15f;
            }
            p.lo = std::min(std::max(lo, 0.0f), 1.0f);
            p.hi = std::min(std::max(hi, 0.0f), 1.0f);
            p.end = now + p.ms;
            p.due = 0;
            r.running = p;
        }

        // Motor Mash's led_mix: a to b by k (0..1), per channel.
        uint32_t mix(uint32_t a, uint32_t b, float k)
        {
            if (k <= 0.0f)
                return a;
            if (k >= 1.0f)
                return b;
            uint32_t r = 0;
            for (int i = 0; i < 24; i += 8)
            {
                const float from = static_cast<float>((a >> i) & 255u), to = static_cast<float>((b >> i) & 255u);
                r |= static_cast<uint32_t>(from + (to - from) * k + 0.5f) << i;
            }
            return r;
        }
    } // namespace

    uint64_t nowMs()
    {
        using namespace std::chrono;
        return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }

    void setLightEnabled(bool on) { g_enabled.store(on, std::memory_order_relaxed); }
    bool lightEnabled() { return g_enabled.load(std::memory_order_relaxed); }

    void setLight(int port, uint32_t rgb, unsigned mode, const char *reason)
    {
        if (port < 0 || port >= kPorts)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        Light &l = g_lights[port];
        l.set = true;
        l.base = rgb & 0xffffffu;
        l.mode = mode;
        l.reason = reason ? reason : "";
    }

    void clearLight(int port)
    {
        if (port < 0 || port >= kPorts)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_lights[port] = Light{};
    }

    void flash(int port, uint32_t rgb, uint32_t ms, const char *reason, int repeats)
    {
        if (port < 0 || port >= kPorts || ms == 0)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        Light &l = g_lights[port];
        l.flashRgb = rgb & 0xffffffu;
        l.flashMs = ms;
        l.flashRepeats = repeats < 1 ? 1 : repeats;
        l.flashStart = nowMs();
        l.flashReason = reason ? reason : "";
    }

    void strobe(int port, uint32_t rgb, uint32_t ms, const char *reason)
    {
        if (port < 0 || port >= kPorts)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        Light &l = g_lights[port];
        l.strobeRgb = rgb & 0xffffffu;
        l.strobeEnd = nowMs() + ms;
        l.strobeReason = reason ? reason : "";
    }

    bool composeLight(int port, uint64_t now, uint32_t &rgb, char *reason, int reasonBytes)
    {
        if (port < 0 || port >= kPorts || !lightEnabled())
            return false;
        Light l;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            l = g_lights[port];
        }
        if (!l.set)
            return false;
        uint32_t c = l.base;
        const char *over = nullptr, *what = "";
        if (l.mode & kDim)
            c = (((c >> 16) & 255u) / 3u) << 16 | (((c >> 8) & 255u) / 3u) << 8 | (c & 255u) / 3u;
        if (l.mode & kPulse)
        {
            // Four pulses a second towards white (Motor Mash's), a quarter to a half of the way.
            c = mix(c, 0xffffffu, 0.25f + 0.25f * static_cast<float>(std::sin(static_cast<double>(now) * 0.0251)));
            over = "pulse";
        }
        const uint64_t flashTotal = static_cast<uint64_t>(l.flashMs) * static_cast<uint64_t>(l.flashRepeats);
        if (l.flashMs && now >= l.flashStart && now - l.flashStart < flashTotal)
        {
            // Each repeat: held for its first third, then faded out.
            const uint64_t into = (now - l.flashStart) % l.flashMs;
            const float k = static_cast<float>(l.flashMs - into) / static_cast<float>(l.flashMs) * 1.5f;
            c = mix(c, l.flashRgb, k);
            over = "flash";
            what = l.flashReason;
        }
        if (now < l.strobeEnd)
        {
            c = (now / 70u) & 1u ? l.strobeRgb : 0u;
            over = "strobe";
            what = l.strobeReason;
        }
        rgb = c;
        if (reason && reasonBytes > 0)
        {
            if (over && *what)
                std::snprintf(reason, static_cast<size_t>(reasonBytes), "%s, %s %s", l.reason, over, what);
            else if (over)
                std::snprintf(reason, static_cast<size_t>(reasonBytes), "%s, %s", l.reason, over);
            else
                std::snprintf(reason, static_cast<size_t>(reasonBytes), "%s%s", l.reason,
                              l.mode & kDim ? ", dimmed" : "");
        }
        return true;
    }

    void setRumbleStrength(int percent) { g_strength.store(std::min(std::max(percent, 0), 100)); }

    void rumble(int port, float lo, float hi, uint32_t ms, const char *reason, uint32_t delayMs, bool raw)
    {
        if (port < 0 || port >= kPorts || ms == 0 || g_strength.load() <= 0 || (lo <= 0.0f && hi <= 0.0f))
            return;
        Pulse p;
        p.askLo = lo;
        p.askHi = hi;
        p.ms = ms;
        p.raw = raw;
        p.reason = reason ? reason : "";
        const uint64_t now = nowMs();
        std::lock_guard<std::mutex> lock(g_rumbleMutex);
        if (delayMs == 0)
        {
            play(port, p, now);
            return;
        }
        // The second part of a two-part effect: kept until it is due (composeRumble plays it).
        for (Pulse &w : g_rumbles[port].waiting)
            if (w.due == 0)
            {
                w = p;
                w.due = now + delayMs;
                return;
            }
    }

    void stopRumble(int port)
    {
        if (port < 0 || port >= kPorts)
            return;
        std::lock_guard<std::mutex> lock(g_rumbleMutex);
        Rumble &r = g_rumbles[port];
        if (logOn() && r.running.end > nowMs())
            std::fprintf(stderr, "[padfx] port %d rumble stopped (%s cut short)\n", port + 1, r.running.reason);
        r.running = Pulse{};
        for (Pulse &w : r.waiting)
            w = Pulse{};
    }

    bool composeRumble(int port, uint64_t now, float &lo, float &hi, uint32_t &leftMs, const char *&reason)
    {
        if (port < 0 || port >= kPorts)
            return false;
        std::lock_guard<std::mutex> lock(g_rumbleMutex);
        Rumble &r = g_rumbles[port];
        // Waiting pulses that are due, oldest first, through the same rule as a new request.
        for (;;)
        {
            Pulse *next = nullptr;
            for (Pulse &w : r.waiting)
                if (w.due != 0 && w.due <= now && (!next || w.due < next->due))
                    next = &w;
            if (!next)
                break;
            const Pulse p = *next;
            *next = Pulse{};
            play(port, p, p.due);
        }
        const int strength = g_strength.load();
        if (strength <= 0 || r.running.end <= now)
            return false;
        const float s = static_cast<float>(strength) / 100.0f;
        lo = r.running.lo * s;
        hi = r.running.hi * s;
        leftMs = static_cast<uint32_t>(r.running.end - now);
        reason = r.running.reason;
        return true;
    }

    void setTriggersEnabled(bool on) { g_triggersEnabled.store(on, std::memory_order_relaxed); }
    bool triggersEnabled() { return g_triggersEnabled.load(std::memory_order_relaxed); }

    void setTriggers(int port, TriggerEffect right, TriggerEffect left, const char *reason)
    {
        if (port < 0 || port >= kPorts)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        TriggerState &s = g_triggers[port];
        s.set = true;
        s.t.right = right;
        s.t.left = left;
        s.t.reason = reason ? reason : "";
    }

    void clearTriggers(int port, const char *reason)
    {
        if (port < 0 || port >= kPorts)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_triggers[port] = TriggerState{};
        g_triggers[port].t.reason = reason ? reason : "";
    }

    bool composeTriggers(int port, Triggers &out)
    {
        if (port < 0 || port >= kPorts)
            return false;
        std::lock_guard<std::mutex> lock(g_mutex);
        const TriggerState &s = g_triggers[port];
        if (!triggersEnabled() || !s.set || (s.t.right.mode == kTriggerOff && s.t.left.mode == kTriggerOff))
        {
            out.reason = s.t.reason; // why they are off
            return false;
        }
        out = s.t;
        return true;
    }

    void triggerBytes(const TriggerEffect &e, uint8_t out[11])
    {
        for (int i = 0; i < 11; ++i)
            out[i] = 0;
        out[0] = e.mode;
        out[1] = e.a;
        out[2] = e.b;
        out[3] = e.c;
    }

    float triggerImpulse(const TriggerEffect &e, bool pulse)
    {
        if (e.mode == kTriggerResist)
            return e.b < 40 ? 0.0f : static_cast<float>(e.b) / 255.0f * 0.45f;
        if (e.mode == kTriggerVibrate)
            return pulse ? static_cast<float>(e.b) / 255.0f * 0.7f : 0.0f;
        return 0.0f;
    }
}
