#pragma once

// (VR_DESIGN.md) The picture drawn twice, once an eye, from one draw list (way B only: the 3D whose corners the graphics card
// places). The camera of each 3D block lies in its constants, and a corner is in the camera's space (x right, y up, z into
// the picture, in game units) before it is projected: an eye's view is that space turned and moved, with the eye's own
// projection. The 2D goes on a panel that hangs before the game's camera; what covers the whole screen covers each eye.

#include <cstdint>
#include <vector>

namespace rc::rd
{
    struct EyeView
    {
        // A point P of the game camera's space is m * P + t in the eye's.
        float m[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
        float t[3] = {};
        // The edges of the eye's picture as tangents: left and down negative.
        float left = -1.0f, right = 1.0f, up = 1.0f, down = -1.0f;
    };
    struct Stereo
    {
        EyeView eye[2];
        // The panel: its distance from the game's camera (game units), half its width and height as tangents.
        float panelDistance = 400.0f, panelHalfWidth = 0.6f, panelHalfHeight = 0.34f;
        float panelUp = 0.0f; // its middle above the camera's own height, as a tangent
        uint32_t lines = 240; // the PS2 picture's height, in which the projection and the 2D are given
    };

    // One block's twenty constant quadwords (shape.comp Consts: the matrix, VF21 the viewer in the block's space, VF23, VF09
    // the picture's centre, VF10 the scales) for an eye.
    void stereoConstants(uint32_t *words, const EyeView &eye, uint32_t lines);
    struct Gs2dPrim;
    // A 2D record put on the panel; one that covers the screen stays. One wholly or partly behind the eye draws nothing.
    void stereoPanel(Gs2dPrim &r, const Stereo &s, const EyeView &eye);
}
