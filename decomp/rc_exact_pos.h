#pragma once
// Enhanced recomp: the part of a position the original cuts off before it draws (NOTES.md "Moving things at whole PS2
// pixels"). Positions are 24.8 fixed point; the cars are drawn at that, but the camera, the cars' shadows and the effects
// at whole world units, about 3 pixels of a 1080-line window at the chase camera's distance, each stepping by itself. Here
// the fractions are kept beside the game's data, which is unchanged, and added where the original turns the cut
// positions to floats. Off (all zero) when the draws are compared with the original's (rc::realtime()) and with
// RC_WHOLE_PIXELS=1.
#include "rc_realtime.h"
#include "rc_decomp.h"
#include "../render/gfx/whole_pixels.h"

#include <cmath>
#include <cstring>

namespace rc::exactpos {

struct Vec3
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

inline bool on()
{
    static const bool yes = realtime() && !rc::rd::wholePixels();
    return yes;
}

inline float part(int32_t fixed) { return static_cast<float>(fixed & 0xff) * (1.0f / 256.0f); } // what >> 8 drops

// The fractions of three 24.8 words.
inline Vec3 of(uint32_t address)
{
    if (!on())
        return {};
    int32_t v[3];
    std::memcpy(v, guest_host(address), 12);
    return {part(v[0]), part(v[1]), part(v[2])};
}

// The view matrix in use (View3dFrameInit): what its whole-unit translation leaves out of the camera's position. Added by
// the renderer's camera, the transparent pass's and the effects' while that translation is still the view's.
void noteView(uint32_t matrix);
// The camera is a blend of two steps this frame (RcInterpBeginCamera), its translation rounded by itself: what that
// leaves out.
void noteBlended(uint32_t camera, Vec3 rest, bool blended = true);
Vec3 view(const int32_t (&translation)[3]);

// What LsCameraToRdr added to the renderer's camera. Taken off again where the camera's place decides more than the
// picture: which objects are in view and how far off, and so which effects start.
void noteRenderer(Vec3 rest);
Vec3 renderer();
inline float whole(float coordinate, float rest) { return on() ? std::nearbyint(coordinate - rest) : coordinate; } // the original's, an integer

// What the effects' camera (visFxVarG.ps2CameraTrans, kept at whole units: where glints and rain start is decided from it,
// and those draw from the random numbers some sounds share) leaves out; for the draws placed from the camera.
void noteEffectsView(Vec3 rest);
Vec3 effectsView();

// What the last car, wheel or aerial position fetched as whole units (VfxCarPositionVal and the like) left out.
void noteLast(Vec3 rest);
Vec3 last();

// What a GTE rotation of three shorts by a 4.12 matrix cuts off (PS2C_GteMatrixMulVec16: each row's sum >> 12).
Vec3 turned(uint32_t matrix, int32_t x, int32_t y, int32_t z);

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

// While one is alive the effects' quads (visfx.cpp's sprites, ribbons and quads of whole-unit corners) are moved by it: for
// an effect that places all it draws from a position cut to whole units.
class Shift
{
public:
    explicit Shift(Vec3 by);
    ~Shift();
    Shift(const Shift &) = delete;
    Shift &operator=(const Shift &) = delete;

private:
    Vec3 m_before;
};
const Vec3 &shift();

} // namespace rc::exactpos
