#pragma once

// (VR_DESIGN.md) Experimental VR, seated: the race seen from the game's own camera, drawn once an eye.
//   RC_VR=fake            both eyes side by side in the window, with a pretend headset (no VR software needed)
//   RC_VR_POSE=y,p,r,x,y,z  the pretend head: yaw, pitch and roll in degrees (right, up and clockwise positive), then right, up
//                         and forward in centimetres; "sway": it looks about by itself (the default)
//   RC_VR_CAR=<cm>        the world's scale, as the length a car seems to have: 40 a radio-controlled car (the default), 450 a
//                         real one (5 to 1000)
//   RC_VR_DEPTH=<percent> the strength of the depth, i.e. how far apart the eyes are: 100 as in life, 0 flat (to 200)
//   RC_VR_EYE=<w>x<h>     the pixels of an eye's picture

#include "../render/gs2d/stereo.h"

#include <atomic>
#include <cstdint>

namespace rc::vr
{
    // Asked for at the start and drawn by a renderer that can.
    bool on();
    void setAvailable(bool can);
    // A race is running: its pictures are drawn once an eye; the rest (menus, movies, the Track Editor) stays flat.
    void setRace(bool running);
    bool inRace();
    // (decomp/src/rdr.cpp) The player can look round, so whatever is near enough is drawn, also outside the game camera's
    // view; not once this picture's list of calls is nearly full.
    bool seeAround();
    // An eye's picture in pixels, and the two views for the picture about to be drawn (the window's thread). `aspect`: the
    // shape of the game's picture, which the panel keeps.
    void eyeSize(uint32_t &width, uint32_t &height);
    rc::rd::Stereo views(uint32_t lines, float aspect);
}
