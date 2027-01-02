#pragma once

// RC (renderer plan P0 step 3): a host window and input platform in place of raylib's window.
//
// By default the runtime opens a raylib window, presents through it and reads keys and gamepads from it; nothing
// here changes that. A program may install Hooks before PS2Runtime::initialize (RC does it for RC_RENDERER=vk, from
// a static initializer in platform/vk_host.cpp); the runtime then opens no raylib window, keeps raylib's audio
// device, paces its host loop with std::chrono instead of raylib's timer, hands each presented picture to `present`
// and reads input through these calls. The oracle and every program that installs nothing see no change.
//
// All calls are made on the thread that called PS2Runtime::initialize and run (the main thread). Codes are
// raylib's (KEY_*, MOUSE_BUTTON_*, GAMEPAD_BUTTON_*, GAMEPAD_AXIS_*), so the bindings (PS2X_BIND_*) mean the same
// keys in both modes.

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace ps2_host_platform
{
    struct Hooks
    {
        bool (*open)(const char *title); // the window and device; false stops initialisation
        void (*close)();
        bool (*pumpEvents)();            // once per host frame; false once the window was asked to close
        bool (*minimized)();
        bool (*focused)();
        void (*windowSize)(int *width, int *height);
        void (*setScreenMode)(int mode); // ps2_host_display::ScreenMode, at ps2_host_display::renderLines()
        // pixels: RGBA8, width * height * 4 bytes, or null when the picture has not changed since the last call;
        // width or height 0: no picture yet. aspect: the shape to show it at (ps2_host_display::aspect()).
        void (*present)(const uint8_t *pixels, uint32_t width, uint32_t height, float aspect);
        // Input as of the last pumpEvents.
        bool (*keyDown)(int key);
        bool (*keyPressed)(int key); // went down since the pumpEvents before the last one
        bool (*mouseButtonDown)(int button);
        bool (*mouseButtonPressed)(int button);
        void (*mouseDelta)(float *x, float *y);
        void (*setMouseCaptured)(bool captured); // raylib's DisableCursor (true) / EnableCursor (false)
        bool (*gamepadAvailable)(int gamepad);
        bool (*gamepadButtonDown)(int gamepad, int button);
        float (*gamepadAxis)(int gamepad, int axis); // raylib's ranges: sticks -1..1, triggers -1 (released)..1
        // Optional (may be null: always). False while the host does not show the emulated GS picture (RC_VK_PICTURE=native
        // with the native picture on screen): the host loop then skips the VU1/GIF drain, the GS latch and the read-back,
        // and calls present with no picture.
        bool (*wantsGsPicture)();

        // RC (Vulkan R1, the window at parity with the raylib loop). Optional, each may be null (not offered).
        // V-Sync as the settings give it (swapInterval 0 off, 1 on, -1 adaptive) and variable refresh: the host picks
        // its present mode (and makes its swapchain again when it changes).
        void (*setPresentMode)(int swapInterval, bool variableRefresh);
        const char *(*presentModeName)(); // for the logs (PS2X_PRESENT_LOG)
        int (*monitorRefreshHz)();        // the window's monitor's refresh rate (0: unknown)
        bool (*fullscreen)();             // the window is fullscreen now
        // The picture last handed to the screen, as a number that changes with each new picture (the native picture's
        // display cycle); 0: the host does not know (the loop then uses the emulated GS picture's sequence).
        uint64_t (*pictureSequence)();
        // A screenshot of the window as presented (PS2X_PAD_LIVE "shot <name>"): requestCapture before present, then
        // takeCapture after it gives the window's pixels (RGBA8, width * height * 4 bytes, rows top down).
        void (*requestCapture)();
        bool (*takeCapture)(std::vector<uint8_t> &rgba, int &width, int &height);
    };

    inline const Hooks *g_hooks = nullptr;
    // The host loop's last frame time in seconds (raylib's GetFrameTime while hooks are installed).
    inline std::atomic<float> g_frameSeconds{1.0f / 60.0f};
    // The window's first size (ps2_host_display::setInitialWindowSize; 0: the host's default), set before open.
    inline int g_initialWidth = 0, g_initialHeight = 0;

    // What the keyboard typed since the host loop last took it (printable ASCII, in the keyboard's own layout), for text a menu asks for.
    inline std::string g_typed;

    // RC: called once when the game ends (main.cpp leaves with _Exit, so atexit functions do not run).
    inline void (*g_atEnd)() = nullptr;

    // RC (Vulkan R2, platform/gs_off.h): VU1 microprograms are not run (MSCAL / MSCNT only move the VIF1 registers).
    // Set by a host whose renderer reads the game's DMA kicks itself and has given the emulated GS a backend that
    // draws nothing: a program's only output is then PATH1 packets nothing uses. False by default (every other run).
    // While it is set the runtime reports the first EE access to VU1 memory (which would see memory no program wrote).
    inline std::atomic<bool> g_vu1ProgramsOff{false};

    // RC (Vulkan as the default, 2026-12-10): settings.ini's renderer= as the settings read it before main (decomp/
    // rc_settings.cpp, a constructor of priority 101): -1 no such line, 0 vulkan, 1 opengl. The host's own static
    // initializer (platform/vk_host.cpp) picks the renderer from RC_RENDERER, then this, then its default (Vulkan).
    inline int g_rendererSetting = -1;

    // install(nullptr) from a host's open (before it returns false): the host withdrew (its device could not start),
    // and the runtime opens its own raylib window instead (Vulkan to OpenGL fallback).
    inline void install(const Hooks *hooks) { g_hooks = hooks; }
    inline const Hooks *hooks() { return g_hooks; }
}
