#pragma once

// (VR_DESIGN.md) Experimental VR, seated: the race seen from the game's own camera, drawn once an eye.
// Settings: vr=on (settings.ini; Display > Virtual reality), at the next start; the cars' size and the depth at once.
//   RC_VR=on|off          whatever the setting says: the headset (platform/xr.h), or not
//   RC_VR=fake            both eyes side by side in the window, with a pretend headset (no VR software needed)
//   RC_VR_POSE=y,p,r,x,y,z  the pretend head: yaw, pitch and roll in degrees (right, up and clockwise positive), then right, up
//                         and forward in centimetres; "sway": it looks about by itself (the default)
//   RC_VR_CAR=<cm>        the world's scale, as the length a car seems to have: 40 a radio-controlled car, 60 the default, 450 a
//                         real one (5 to 1000)
//   RC_VR_DEPTH=<percent> the strength of the depth, i.e. how far apart the eyes are: 100 as in life, 0 flat (to 200)
//   RC_VR_PANEL=<cm>,<percent>,<degrees>  the panel of the menus and race displays: how far, how big, how high
//   RC_VR_EYE=<w>x<h>     the pixels of an eye's picture (the pretend headset)

#include "../render/gs2d/stereo.h"

#include <atomic>
#include <cstdint>

namespace rc::vr
{
    // The settings' (decomp/rc_settings.cpp, before main and as they change); the variables above win.
    void setWanted(bool headset);
    void setWorld(int carCentimetres, int depthPercent);
    void setPanel(int centimetres, int sizePercent, int degreesUp);
    bool wanted();           // the headset is asked for
    void setHeadset(bool on); // there is one (platform/xr.cpp)
    void setHeadsetHz(int hz); // its pictures a second, 0 while it takes none
    int headsetHz();
    bool pretend();          // RC_VR=fake
    // There is a headset, or a pretend one, and a renderer that can draw for it.
    bool on();
    void setAvailable(bool can);
    // A race or the front end (its menus stand in a 3D scene) is running: its pictures are drawn once an eye; the rest
    // (movies, the Track Editor, split screen) stays on the flat screen.
    void setScene(bool drawn);
    bool inScene();
    // (decomp/src/rdr.cpp) The player can look round, so whatever is near enough is drawn, also outside the game camera's
    // view; not once this picture's list of calls is nearly full.
    bool seeAround();
    float unitsPerMetre(); // game units
    float depth();         // 1: the eyes as far apart as the player's own
    // The player's head in the game camera's axes (x right, y up, z ahead): its own right, up and ahead as rows, its place in
    // game units. For the sound (decomp/rc_spatial.h); from any thread.
    struct Head
    {
        float axis[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
        float at[3] = {};
    };
    void setHead(const Head &h);
    Head head();
    // The views' panel (the race displays, the menus over a race): `aspect` is the shape of the game's picture, which it keeps.
    rc::rd::Stereo panel(float aspect);
    // The pretend headset: an eye's picture in pixels, and the two views for the picture about to be drawn (the window's thread).
    void eyeSize(uint32_t &width, uint32_t &height);
    rc::rd::Stereo views(uint32_t lines, float aspect);
}
