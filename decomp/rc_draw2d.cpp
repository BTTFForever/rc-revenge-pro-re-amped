// The native 2D draws' writer (rc_draw2d.h).
#include "rc_decomp.h"
#include "rc_draw2d.h"
#include "../render/gfx/draw2d_record.h"

#if RC_GFX_TAGS
#include "../platform/gs_off.h"
#endif

#include <cstdlib>
#include <cstring>
#include <vector>

namespace rc::draw2d {

namespace {
namespace rec = rc::rd::draw2d;

struct OpenRecord
{
    int32_t tag = -1; // its quadword in the packet: ours to add to while it is gGfxP2's open tag
    uint32_t buffer = 0, element = 0;
    bool textured = false;
};
OpenRecord g_open;
uint32_t g_element = 1;             // counts elements and packets sent: a record never goes past either
bool g_inElement = false;
std::vector<uint32_t> g_places;     // the guest addresses of the element's records' places
Box g_box;
float g_nudgeX = 0.0f, g_nudgeY = 0.0f; // 1/16 pixels

uint8_t *quadword(uint32_t buffer, int32_t index)
{
    return static_cast<uint8_t *>(guest_host(buffer + static_cast<uint32_t>(index) * 16u));
}

void putPlace(void *at, float kx, float bx, float ky, float by)
{
    const float values[4] = {kx, bx, ky, by};
    std::memcpy(at, values, sizeof values);
}
} // namespace

#if RC_GFX_TAGS
bool native()
{
    // The natives drawing next to recompiled functions (RC_DECOMP=0 or RC_DECOMP_SKIP, RC_SHADOW's comparisons) share the
    // open GIF tag with them, so those runs keep the packets.
    static const bool allowed = []
    {
        const auto set = [](const char *name) { const char *v = std::getenv(name); return v && *v; };
        const char *mode = std::getenv("RC_DRAW2D"), *decomp = std::getenv("RC_DECOMP"), *shadow = std::getenv("RC_SHADOW");
        return !(mode && std::strcmp(mode, "packets") == 0) && !(decomp && decomp[0] == '0') && !(shadow && shadow[0] == '1') &&
               !set("RC_DECOMP_SKIP");
    }();
    static const bool forced = []
    {
        const char *mode = std::getenv("RC_DRAW2D");
        return mode && std::strcmp(mode, "records") == 0;
    }();
    return allowed && (forced || rc::gsoff::active());
}
#endif

namespace {
void put(bool textured, uint64_t st, uint64_t q, uint32_t rgba, float fx, float fy, uint32_t z)
{
    sGfxP2 &gfx = G(gGfxP2);
    const uint32_t buffer = gfx.pDmaBuff.address;
    const uint32_t loops = textured ? 2u : 1u;
    bool add = g_open.tag != -1 && gfx.gifTagIdx == g_open.tag && g_open.buffer == buffer && g_open.element == g_element &&
               g_open.textured == textured;
    if (add)
    {
        uint64_t tag;
        std::memcpy(&tag, quadword(buffer, g_open.tag), 8);
        add = (tag & 0x7FFFu) + loops <= rec::kMaxLoops;
    }
    if (!add)
    {
        const int32_t index = gfx.buffIdx;
        const uint64_t tag[2] = {rec::tagOf(textured) | 1u, rec::kRegsNop};
        std::memcpy(quadword(buffer, index), tag, sizeof tag);
        putPlace(quadword(buffer, index + 1), 1.0f, 0.0f, 1.0f, 0.0f);
        if (g_inElement)
            g_places.push_back(buffer + static_cast<uint32_t>(index + 1) * 16u);
        g_open = {index, buffer, g_element, textured};
        gfx.gifTagIdx = index;
        gfx.buffIdx = index + 2;
    }
    struct
    {
        float x, y;
        uint32_t z, rgba;
    } at{fx, fy, z, rgba};
    std::memcpy(quadword(buffer, gfx.buffIdx), &at, 16);
    if (textured)
    {
        const uint64_t tex[2] = {st, q & 0xFFFFFFFFu};
        std::memcpy(quadword(buffer, gfx.buffIdx + 1), tex, 16);
    }
    uint64_t tag;
    std::memcpy(&tag, quadword(buffer, g_open.tag), 8);
    tag += loops; // NLOOP, below its limit
    std::memcpy(quadword(buffer, g_open.tag), &tag, 8);
    gfx.buffIdx = gfx.buffIdx + static_cast<int32_t>(loops);
}
} // namespace

void lineVertex(float x, float y, uint32_t rgba, uint32_t z) { put(false, 0, 0, rgba, x, y, z); }

void vertex(bool textured, uint64_t st, uint64_t q, uint64_t rgbaLow, uint64_t rgbaHigh, uint64_t xy, uint64_t z)
{
    const int32_t x = static_cast<int32_t>(xy & 0xFFFFu), y = static_cast<int32_t>((xy >> 32) & 0xFFFFu);
    put(textured, st, q, static_cast<uint32_t>((rgbaLow & 0xFFu) | ((rgbaLow >> 32) & 0xFFu) << 8 | (rgbaHigh & 0xFFu) << 16 | ((rgbaHigh >> 32) & 0xFFu) << 24),
        static_cast<float>(x) + g_nudgeX, static_cast<float>(y) + g_nudgeY, static_cast<uint32_t>(z));
    if (g_inElement)
    {
        g_box.minX = std::min(g_box.minX, x);
        g_box.maxX = std::max(g_box.maxX, x);
        g_box.minY = std::min(g_box.minY, y);
        g_box.maxY = std::max(g_box.maxY, y);
    }
}

Nudge::Nudge(float x, float y) : m_x(g_nudgeX), m_y(g_nudgeY)
{
    g_nudgeX += x * 16.0f;
    g_nudgeY += y * 16.0f;
}

Nudge::~Nudge()
{
    g_nudgeX = m_x;
    g_nudgeY = m_y;
}

void begin()
{
    ++g_element;
    g_inElement = true;
    g_places.clear();
    g_box = {};
}

const Box &box() { return g_box; }

void place(float kx, float bx, float ky, float by)
{
    for (const uint32_t address : g_places)
        putPlace(guest_host(address), kx, bx, ky, by);
}

void end()
{
    ++g_element;
    g_inElement = false;
    g_places.clear();
}

void packetSent()
{
    ++g_element;
    g_places.clear();
    g_box = {};
}

} // namespace rc::draw2d
