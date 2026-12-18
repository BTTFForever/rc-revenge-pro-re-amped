// The 2D's triangles (HUD, fonts, sprites, menu boxes) as native draws for the Vulkan renderer (HUD_NATIVE_DESIGN.md):
// written as records of render/gfx/draw2d_record.h in the 2D packet, in order with the register writes around them, with
// one place (scale and anchor) an element instead of vertices rewritten afterwards. OpenGL, the emulated GS beside
// Vulkan, and any comparison with the recompiled originals keep the PS2's GIF packets: the callers ask native().
#pragma once

#include <cstdint>

namespace rc::draw2d {

// The triangles written now go to the renderer as records. RC_DRAW2D=packets: never (to compare the two);
// RC_DRAW2D=records: also beside the emulated GS, whose own picture then lacks them (for RC_FRAME_RECORD's clips).
#if RC_GFX_TAGS
bool native();
#else
constexpr bool native() { return false; }
#endif

// One vertex, in the form the packet's writers have it: ST and Q bits, RGBAQ's and XYZ2's PACKED halves (x | y << 32 in
// 1/16 pixels). Every third ends a triangle. textured false: no ST, Q (the RGBAQ, XYZ2 form).
void vertex(bool textured, uint64_t st, uint64_t q, uint64_t rgbaLow, uint64_t rgbaHigh, uint64_t xy, uint64_t z);
// A line's end (PRIM a line) at a position of its own, not cut to 1/16 pixels: x and y in those units, rgba R lowest.
void lineVertex(float x, float y, uint32_t rgba, uint32_t z);

// While one is alive the vertices are written this far from where their whole positions put them, in pixels: a panel
// that slides by less than a pixel a frame (hud.cpp).
class Nudge
{
public:
    Nudge(float x, float y);
    ~Nudge();
    Nudge(const Nudge &) = delete;
    Nudge &operator=(const Nudge &) = delete;

private:
    float m_x, m_y;
};

// widescreen::AnchorScope: an element's vertices from begin() on share a place, given once their box is known.
struct Box
{
    int32_t minX = 0x10000, maxX = -1, minY = 0x10000, maxY = -1; // 1/16 pixels; maxX -1: no vertex
};
void begin();
const Box &box();
void place(float kx, float bx, float ky, float by);
void end();
// The packet was sent: the next vertex starts a record in the new buffer.
void packetSent();

} // namespace rc::draw2d
