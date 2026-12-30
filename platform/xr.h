#pragma once

// (VR_DESIGN.md) The headset, through OpenXR (experimental): its runtime makes the Vulkan instance and device, gives the head's
// place for each picture and takes the pictures. Everything here runs on the window's thread; focused and
// running may be asked from any. Its rate is rc::vr::headsetHz().

#include "../render/gs2d/stereo.h"
#include "rhi.h"

#include <cstdint>

namespace rc::xr
{
    // Before rhi_init: finds the headset and has its runtime make the device (rhi_vk_set_makers). False: there is none, the
    // reason logged; the game then starts as always.
    bool start();
    // After rhi_init: the session and its pictures. False: as above.
    bool attach();
    // Before rhi_shutdown, then after it.
    void detach();
    void stop();

    bool attached();  // there is a session (the headset may be idle)
    bool running();   // it takes pictures: beginFrame waits for its clock
    bool focused();   // the player wears it and the game is in front

    // Each present: beginFrame waits for the headset's next picture and finds the head; then the eyes or the flat screen are
    // shown (only when there is a new picture, else the last ones stay, turned by the runtime as the head turns); endFrame.
    void beginFrame();
    void endFrame();

    void eyeSize(uint32_t &width, uint32_t &height);
    void flatSize(uint32_t &width, uint32_t &height);
    // The two eyes' views in the game camera's space, for the frame begun.
    rc::rd::Stereo views(float aspect);
    // Records the copy of the finished pictures (RGBA8, in RHI_STATE_SHADER_READ) into the headset's; released() after rhi_submit.
    void showEyes(RhiCommandList cl, RhiTexture left, RhiTexture right, uint32_t width, uint32_t height);
    void showFlat(RhiCommandList cl, RhiTexture picture, uint32_t width, uint32_t height);
    void released();
    // Straight ahead is where the player looks now.
    void recentre();
}
