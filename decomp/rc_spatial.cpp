#include "rc_spatial.h"

#include "rc_decomp.h"
#include "rc_settings.h"
#include "../platform/vr.h"

#include <cstdio>
#include <cstdlib>

namespace rc::spatial {

namespace {

constexpr uint32_t kCamera = sym::cameraVarG, kSplitScreen = sym::mainVarG + 0x368u;
constexpr int32_t kLeap = 500; // game units: a place that moves farther in a frame is another thing's by now

template <typename T>
T &at(uint32_t address) { return *static_cast<T *>(guest_host(address)); }

struct Source
{
    uint32_t follow = 0; // the guest position it stays with; 0: where it was
    int32_t place[3] = {};
};
Source g_sources[audio::SpatialScene::kVoices];
audio::SpatialScene g_scene;
void (*g_sink)(const audio::SpatialScene &) = nullptr;
bool g_on = false;
uint32_t g_position = 0, g_serial = 0;

int32_t between(int32_t a, int32_t b) { return static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b)) >> 8; }

void take(Source &s, uint32_t position)
{
    GuestFrame frame(0x10);
    const uint32_t stack = frame.local<uint8_t>(0).address; // everything the callers keep on it lies above, within its 64 KB
    s.follow = position - stack < 0x10000u ? 0u : position;
    for (uint32_t i = 0; i < 3; ++i)
        s.place[i] = at<int32_t>(position + i * 4u);
}

} // namespace

bool on() { return g_on; }

Placed::Placed(uint32_t position) { g_position = position; }
Placed::~Placed() { g_position = 0; }

void started(int32_t voice)
{
    if (!g_on || voice < 0 || voice >= static_cast<int32_t>(audio::SpatialScene::kVoices))
        return;
    audio::SpatialScene::Source &out = g_scene.source[static_cast<uint32_t>(voice)];
    out.placed = g_position != 0;
    out.serial = ++g_serial;
    if (g_position != 0)
        take(g_sources[voice], g_position);
}

void moved(int32_t voice, uint32_t position)
{
    if (g_on && voice >= 0 && voice < static_cast<int32_t>(audio::SpatialScene::kVoices) && g_scene.source[static_cast<uint32_t>(voice)].placed)
        take(g_sources[voice], position);
}

void frame()
{
    const bool now = g_sink && vr::on() && vr::inScene() && settings::get().vrSound && at<uint8_t>(kSplitScreen) == 0;
    if (now != g_on)
    {
        std::fprintf(stderr, "[spatial] sound around the player %s\n", now ? "on" : "off");
        g_on = now;
        g_scene = audio::SpatialScene{};
        g_scene.on = now;
        if (!now)
            g_sink(g_scene);
    }
    if (!now)
        return;
    static const bool log = [] { const char *v = std::getenv("RC_SPATIAL_LOG"); return v && *v == '1'; }();
    static uint32_t frames = 0;
    ++frames;
    const bool mirrored = G(mirrorVarG).bMirrored != 0; // the picture is turned over then, so its left is the camera's right
    for (uint32_t v = 0; v < audio::SpatialScene::kVoices; ++v)
    {
        audio::SpatialScene::Source &out = g_scene.source[v];
        if (!out.placed)
            continue;
        Source &s = g_sources[v];
        if (s.follow != 0)
        {
            int32_t fresh[3];
            bool near = true;
            for (uint32_t i = 0; i < 3; ++i)
            {
                fresh[i] = at<int32_t>(s.follow + i * 4u);
                const int32_t d = between(fresh[i], s.place[i]);
                near = near && d > -kLeap && d < kLeap;
            }
            if (near)
                for (uint32_t i = 0; i < 3; ++i)
                    s.place[i] = fresh[i];
            else
                s.follow = 0;
        }
        // Into the camera's axes: its matrix's columns are its right, up and ahead (4096: 1).
        float d[3];
        for (uint32_t i = 0; i < 3; ++i)
            d[i] = static_cast<float>(between(s.place[i], at<int32_t>(kCamera + 0xcu + i * 4u)));
        for (uint32_t k = 0; k < 3; ++k)
        {
            float sum = 0.0f;
            for (uint32_t i = 0; i < 3; ++i)
                sum += d[i] * static_cast<float>(at<int16_t>(kCamera + 0x24u + k * 6u + i * 2u)) * (1.0f / 4096.0f);
            out.at[k] = k == 0 && mirrored ? -sum : sum;
        }
        // RC_SPATIAL_LOG=1 (a test aid): twice a second each placed voice's place from the camera, in metres of the player's.
        if (log && frames % 30u == 0u)
        {
            const float m = vr::unitsPerMetre();
            std::fprintf(stderr, "[spatial] %u voice %u at %.2f right %.2f up %.2f ahead%s\n", frames, v, out.at[0] / m, out.at[1] / m, out.at[2] / m,
                         s.follow ? "" : " (left there)");
        }
    }
    g_sink(g_scene);
}

void setSink(void (*sink)(const audio::SpatialScene &scene)) { g_sink = sink; }

} // namespace rc::spatial
