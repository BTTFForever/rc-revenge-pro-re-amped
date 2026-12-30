#pragma once

// (VR_DESIGN.md, stage 3) The headset's controllers as an ordinary gamepad: a virtual SDL one, "VR controllers", there while the
// player holds them, so the menus, the bindings, the prompts and the rumble work as for any other. Only platform/xr.cpp uses
// this, on the window's thread.

#include <openxr/openxr.h>

namespace rc::xrpad
{
    // After the session is made: the actions and what they are on each known controller. False: the game goes on without them.
    bool create(XrInstance instance, XrSession session);
    // Each headset frame. focused: the game gets the controllers' input. True once when the player asks for straight ahead to be
    // where they look (both sticks pressed in for a second).
    bool update(bool focused);
    void destroy();
}
