#include "vr.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace rc::vr
{
    namespace
    {
        std::atomic<bool> g_can{false}, g_scene{false}, g_wanted{false}, g_headset{false};
        std::atomic<int> g_hz{0}, g_car{60}, g_depth{100}; // a second, centimetres, percent
        std::atomic<int> g_panelAway{100}, g_panelSize{100}, g_panelUp{0}; // centimetres, percent, degrees
        std::mutex g_headLock;
        Head g_head;

        // A car's length in game units (the wheels of the player's cars are 77 to 80 apart, front to back).
        constexpr float kCarLength = 125.0f;

        struct Fake
        {
            bool on = false, sway = true;
            float pose[6] = {};
            uint32_t width = 1600u, height = 1728u;
            Fake()
            {
                const char *v = std::getenv("RC_VR");
                on = v && std::strcmp(v, "fake") == 0;
                if (!on)
                    return;
                if (const char *p = std::getenv("RC_VR_POSE"); p && *p && std::strcmp(p, "sway") != 0)
                    sway = std::sscanf(p, "%f,%f,%f,%f,%f,%f", &pose[0], &pose[1], &pose[2], &pose[3], &pose[4], &pose[5]) < 1;
                unsigned w = 0, h = 0;
                if (const char *e = std::getenv("RC_VR_EYE"); e && std::sscanf(e, "%ux%u", &w, &h) == 2 && w >= 640u && h >= 480u && w <= 8192u && h <= 8192u)
                    width = w, height = h;
                std::fprintf(stderr, "[vr] experimental: a pretend headset, %ux%u an eye, head %s\n", width, height, sway ? "swaying" : "held");
            }
        };
        const Fake &fake()
        {
            static const Fake f;
            return f;
        }
    }

    void setWanted(bool headset) { g_wanted.store(headset, std::memory_order_relaxed); }
    void setWorld(int carCentimetres, int depthPercent)
    {
        if (const char *s = std::getenv("RC_VR_CAR"); s && std::atoi(s) > 0)
            carCentimetres = std::atoi(s);
        if (const char *s = std::getenv("RC_VR_DEPTH"); s && *s)
            depthPercent = std::atoi(s);
        g_car.store(std::clamp(carCentimetres, 5, 1000), std::memory_order_relaxed);
        g_depth.store(std::clamp(depthPercent, 0, 200), std::memory_order_relaxed);
    }
    void setPanel(int centimetres, int sizePercent, int degreesUp)
    {
        if (const char *s = std::getenv("RC_VR_PANEL"); s && *s)
            std::sscanf(s, "%d,%d,%d", &centimetres, &sizePercent, &degreesUp);
        g_panelAway.store(std::clamp(centimetres, 30, 1000), std::memory_order_relaxed);
        g_panelSize.store(std::clamp(sizePercent, 30, 200), std::memory_order_relaxed);
        g_panelUp.store(std::clamp(degreesUp, -40, 40), std::memory_order_relaxed);
    }
    void setHead(const Head &h)
    {
        const std::lock_guard<std::mutex> lock(g_headLock);
        g_head = h;
    }
    Head head()
    {
        const std::lock_guard<std::mutex> lock(g_headLock);
        return g_head;
    }
    bool wanted()
    {
        if (const char *v = std::getenv("RC_VR"); v && *v)
            return std::strcmp(v, "on") == 0 || std::strcmp(v, "1") == 0;
        return g_wanted.load(std::memory_order_relaxed);
    }
    void setHeadset(bool there) { g_headset.store(there, std::memory_order_relaxed); }
    void setHeadsetHz(int hz) { g_hz.store(hz, std::memory_order_relaxed); }
    int headsetHz() { return g_hz.load(std::memory_order_relaxed); }
    bool pretend() { return fake().on; }
    bool on() { return (g_headset.load(std::memory_order_relaxed) || fake().on) && g_can.load(std::memory_order_relaxed); }
    void setAvailable(bool can)
    {
        g_can.store(can, std::memory_order_relaxed);
        if (!fake().on && !g_headset.load(std::memory_order_relaxed))
            return;
        if (can)
            std::fprintf(stderr, "[vr] cars %d cm long (%.0f game units a metre), depth %d%%\n", g_car.load(), unitsPerMetre(), g_depth.load());
        else
            std::fprintf(stderr, "[vr] off: it needs Vulkan (Native) with the 3D on the graphics card\n");
    }
    void setScene(bool drawn) { g_scene.store(drawn, std::memory_order_relaxed); }
    bool inScene() { return g_scene.load(std::memory_order_relaxed); }

    float unitsPerMetre() { return kCarLength * 100.0f / static_cast<float>(g_car.load(std::memory_order_relaxed)); }
    float depth() { return static_cast<float>(g_depth.load(std::memory_order_relaxed)) * 0.01f; }

    rc::rd::Stereo panel(float aspect)
    {
        rc::rd::Stereo s;
        // Its size is an angle: farther away it looks as big. A metre is nearer than the player's car at a toy's scale.
        s.panelDistance = unitsPerMetre() * static_cast<float>(g_panelAway.load(std::memory_order_relaxed)) * 0.01f;
        s.panelHalfWidth = 0.62f * static_cast<float>(g_panelSize.load(std::memory_order_relaxed)) * 0.01f;
        s.panelUp = std::tan(static_cast<float>(g_panelUp.load(std::memory_order_relaxed)) * 0.01745329252f);
        s.panelHalfHeight = s.panelHalfWidth / (aspect > 0.1f ? aspect : 4.0f / 3.0f);
        return s;
    }

    void eyeSize(uint32_t &width, uint32_t &height)
    {
        width = fake().width;
        height = fake().height;
    }

    rc::rd::Stereo views(uint32_t lines, float aspect)
    {
        const Fake &f = fake();
        float p[6];
        std::memcpy(p, f.pose, sizeof(p));
        if (f.sway)
        {
            const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            const auto wave = [t](double seconds, float size) { return size * static_cast<float>(std::sin(t * 6.283185307 / seconds)); };
            p[0] = wave(9.0, 40.0f), p[1] = wave(7.0, 12.0f), p[2] = wave(11.0, 5.0f);
            p[3] = wave(5.0, 10.0f), p[4] = wave(6.0, 5.0f), p[5] = wave(8.0, 5.0f);
        }
        const float rad = 0.01745329252f;
        const float cy = std::cos(p[0] * rad), sy = std::sin(p[0] * rad), cp = std::cos(p[1] * rad), sp = std::sin(p[1] * rad), cr = std::cos(p[2] * rad),
                    sr = std::sin(p[2] * rad);
        // The head's axes in the game camera's space (x right, y up, z forward): forward by yaw and pitch, then the roll.
        const float fw[3] = {sy * cp, sp, cy * cp}, r0[3] = {cy, 0.0f, -sy}, u0[3] = {-sy * sp, cp, -cy * sp};
        float rt[3], up[3];
        for (int i = 0; i < 3; ++i)
        {
            rt[i] = r0[i] * cr - u0[i] * sr;
            up[i] = u0[i] * cr + r0[i] * sr;
        }
        const float scale = unitsPerMetre(), apart = depth();
        Head h;
        for (int i = 0; i < 3; ++i)
        {
            h.axis[0][i] = rt[i], h.axis[1][i] = up[i], h.axis[2][i] = fw[i];
            h.at[i] = p[3 + i] * 0.01f * scale;
        }
        setHead(h);
        rc::rd::Stereo s = panel(aspect);
        s.lines = lines;
        for (int e = 0; e < 2; ++e)
        {
            rc::rd::EyeView &v = s.eye[e];
            for (int i = 0; i < 3; ++i)
            {
                v.m[0][i] = rt[i];
                v.m[1][i] = up[i];
                v.m[2][i] = fw[i];
            }
            const float half = (e ? 0.0315f : -0.0315f) * scale * apart; // half of 63 mm
            for (int k = 0; k < 3; ++k)
                v.t[k] = -(v.m[k][0] * p[3] + v.m[k][1] * p[4] + v.m[k][2] * p[5]) * 0.01f * scale - (k == 0 ? half : 0.0f);
            // A usual headset's field: wider to the outside and down.
            v.left = e ? -0.87f : -1.28f;
            v.right = e ? 1.28f : 0.87f;
            v.up = 1.0f;
            v.down = -1.32f;
        }
        return s;
    }
}
