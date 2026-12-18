#include "rc_exact_pos.h"

namespace rc::exactpos {

namespace {
constexpr uint32_t kCameras = sym::cameraVarG, kCameraBytes = 0x5b8u, kCameraCount = 2u;
constexpr uint32_t kPos = 0xcu, kMatrix = 0x24u, kTranslation = 0x14u; // sCamera: pos, matrix; mat3n: its translation
int32_t g_translation[3]{};
Vec3 g_view, g_renderer, g_effectsView, g_shift, g_last;
struct Blended
{
    bool is = false;
    Vec3 rest;
} g_blended[kCameraCount];
} // namespace

void noteBlended(uint32_t camera, Vec3 rest, bool blended)
{
    if (const uint32_t k = (camera - kCameras) / kCameraBytes; k < kCameraCount)
        g_blended[k] = {blended && on(), rest};
}

void noteView(uint32_t matrix)
{
    g_view = {};
    if (!on())
        return;
    std::memcpy(g_translation, guest_host(matrix + kTranslation), 12);
    for (uint32_t k = 0; k < kCameraCount; ++k)
        if (const uint32_t camera = kCameras + k * kCameraBytes; matrix == camera + kMatrix)
        {
            if (g_blended[k].is)
            {
                g_view = g_blended[k].rest;
                return;
            }
            // The camera's modes end with the translation the position >> 8; a shake then adds whole units. A translation
            // far from the position is something else's: used as it is.
            int32_t pos[3];
            std::memcpy(pos, guest_host(camera + kPos), 12);
            for (uint32_t a = 0; a < 3; ++a)
                if (const int64_t apart = static_cast<int64_t>(pos[a] >> 8) - g_translation[a]; apart > 40 || apart < -40)
                    return;
            g_view = {part(pos[0]), part(pos[1]), part(pos[2])};
        }
}

Vec3 view(const int32_t (&translation)[3])
{
    return std::memcmp(translation, g_translation, 12) == 0 ? g_view : Vec3{};
}

void noteRenderer(Vec3 rest) { g_renderer = rest; }
Vec3 renderer() { return g_renderer; }

void noteEffectsView(Vec3 rest) { g_effectsView = rest; }
Vec3 effectsView() { return g_effectsView; }

void noteLast(Vec3 rest) { g_last = on() ? rest : Vec3{}; }
Vec3 last() { return g_last; }

Vec3 turned(uint32_t matrix, int32_t x, int32_t y, int32_t z)
{
    if (!on())
        return {};
    int16_t m[9];
    std::memcpy(m, guest_host(matrix), sizeof(m));
    const auto row = [&](int r) { return static_cast<float>((m[3 * r] * x + m[3 * r + 1] * y + m[3 * r + 2] * z) & 0xfff) * (1.0f / 4096.0f); };
    return {row(0), row(1), row(2)};
}

Shift::Shift(Vec3 by) : m_before(g_shift) { g_shift = by; }
Shift::~Shift() { g_shift = m_before; }
const Vec3 &shift() { return g_shift; }

} // namespace rc::exactpos
