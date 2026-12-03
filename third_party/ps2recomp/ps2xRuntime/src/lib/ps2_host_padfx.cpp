// RC: the controller effects' shared state (runtime/ps2_padfx.h). The game thread writes each port's light; the window
// thread composes it when it sends (ps2_host_gamepad.cpp). One small mutex: a light is several values that must be read
// together (a flash's colour, start and length), and both sides touch it about once a frame.
#include "runtime/ps2_padfx.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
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
}
