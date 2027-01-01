#pragma once

#include "ps2x/iop/iop_pad.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace ps2_host_input
{
    constexpr uint32_t kPadPorts = 4u; // the game's own two, and players 3 and 4 (ps2_input_bindings::setPlayers)

    void setInputFrameCounter(const std::atomic<uint64_t> *counter); // The clock PS2X_PAD_RECORD and PS2X_PAD_REPLAY use.

    void setFieldCounter(const std::atomic<uint64_t> *counter);
    void sample();
    void releaseMouse();
    void requestLiveQuit(); // the same from code (the reference corpus ends a run at a game frame)
    bool liveQuit(); // test aid: a PS2X_PAD_LIVE line "quit" ends the game as the window's close button does
    [[nodiscard]] ps2x::iop::PadInputState padState(uint32_t port); // sampled now (the IOP's pad; before snapshots)
    // RC (batch P3): one snapshot per logic frame. beginLogicFrame (the game's InputSnapshot, through
    // ps2_input_bindings::beginLogicFrame) samples both ports and their analog throttle together, records them
    // (PS2X_PAD_RECORD); libpad's reads (framePadState) and the throttle reads (frameThrottle) of that frame answer
    // from it. Before the first one they sample at the call, as padState does.
    void beginLogicFrame();
    [[nodiscard]] ps2x::iop::PadInputState framePadState(uint32_t port);
    bool frameThrottle(uint32_t port, float *accelerate, float *brake);
    // The game's DualShock 2 motors on a port (from the emulated pad or libpad's actuator call): to its gamepad.
    void setPadVibration(uint32_t port, uint8_t small, uint8_t large);
    // Test aid: a PS2X_PAD_LIVE line "shot <name>" asked for a screenshot (PS2X_SCREENSHOT_DIR/<name>.png).
    bool takeScreenshotRequest(std::string &name);
    // Test aid (Vulkan R1): a window key (F11) pressed on the keyboard or by a PS2X_PAD_LIVE "key" line; the host
    // platform's loop reads its F11 through this, so a test can switch fullscreen.
    bool windowKeyPressed(int key);
}
