#pragma once

#include <cstdint>
#include <vector>

// RC: presenting the window's finished OpenGL picture through a DXGI flip-model swap chain (Windows, MinGW builds;
// PS2X_DXGI_PRESENT is defined where it is compiled). The picture is still drawn by OpenGL into the window's default
// framebuffer (raylib, the debug panel, overlays, screenshots unchanged); at the swap (raylib's EndDrawing ->
// glfwSwapBuffers, wrapped at link time with -Wl,--wrap=glfwSwapBuffers) it is copied into a Direct3D 11 texture shared
// with OpenGL through WGL_NV_DX_interop2, copied to the swap chain's back buffer and presented with
// IDXGISwapChain::Present. Borderless fullscreen then gets independent flip and variable refresh the way a D3D game
// does, without the driver's "OpenGL present method" setting. NOTES.md "DXGI presentation (2026-12-08)".
namespace ps2_dxgi_present
{
    // With the window's GL context current, after the window exists: sets up the swap chain unless PS2X_PRESENT_DXGI=0
    // or something is unavailable. Logs the chosen path once. Returns whether DXGI presents.
    bool initialize();
    bool active();
    // The mode from the settings: interval 1 V-Sync, 0 off, -1 adaptive; vrr: variable refresh; monitorHz for adaptive.
    void setMode(int interval, bool vrr, int monitorHz);
    // Releases everything (before the window and its GL context go).
    void shutdown();

    // PS2X_PRESENT_LOG: cumulative counters. presents: Present calls; the rest from IDXGISwapChain::GetFrameStatistics
    // (statsValid false when unavailable): shown = PresentCount (the last displayed present's number), syncRefresh =
    // SyncRefreshCount (the screen's refreshes), presentRefresh = PresentRefreshCount. presentMsMax/Sum: time in the
    // present (copy + Present) since the last call; composition: DXGI_FRAME_PRESENTATION_MODE from the swap chain's media
    // statistics (0 composed, 1 overlay, 2 none, 3 composition failure; -1 unknown).
    struct Stats
    {
        bool active = false;
        bool statsValid = false;
        uint64_t presents = 0u;
        uint64_t shown = 0u, syncRefresh = 0u, presentRefresh = 0u;
        double presentMsMax = 0.0, presentMsSum = 0.0;
        uint64_t timedPresents = 0u;
        int composition = -1;
        bool tearing = false;
    };
    Stats takeStats();

    // Test aid (PS2X_PAD_LIVE "shot"): read back the next presented picture (what the swap chain shows, top row first,
    // RGBA8). requestCapture before the present; takeCapture after it.
    void requestCapture();
    bool takeCapture(std::vector<uint8_t> &rgba, int &width, int &height);
}
