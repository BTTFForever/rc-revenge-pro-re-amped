#pragma once

#include <cstdint>

namespace ps2_host_display
{
    // The picture's shape. RC: 0 follows the window (the monitor in fullscreen) between 4:3 and 32:9; outside those the
    // picture keeps the nearer one with black bars.
    void setAspect(float aspect);
    float aspect();
    inline constexpr float kAutoAspectMin = 4.0f / 3.0f, kAutoAspectMax = 32.0f / 9.0f;
    // RC: the shape setAspect(0) gives for the window as the window loop last saw it. From any thread.
    float autoAspect();
    void setFitWindow(bool enabled);
    // RC: a 4:3 picture on screen (the startup screens, a movie): shown at 4:3 with black bars whatever the aspect
    // and the fit-to-window setting, until turned off. From any thread.
    // bars: the fraction of the picture's height above and below it that is empty (Europe's movies), cropped with the border.
    void setKeepFourThree(bool enabled, float bars = 0.0f);
    // The fraction of the picture's width and of its height cropped from each edge when it is shown (0: none): the
    // game's unpainted border (decomp/rc_decomp.h, overscanZoom). The same fraction on all sides keeps the aspect.
    void setOverscanCrop(float fraction);
    void setStartMaximized(bool enabled);
    void setHeadless(bool enabled);
    // The window's first size (0: the default 640x480).
    void setInitialWindowSize(int width, int height);
    // From any thread; the window loop applies it: how the picture is on the monitor, with setRenderLines' resolution (which
    // the picture is drawn at in every mode). A window takes that size; borderless covers the monitor at its own mode and the
    // picture is scaled; exclusive sets the monitor to that mode (borderless where it has none).
    enum ScreenMode : int { ScreenWindow = 0, ScreenBorderless, ScreenExclusive };
    void requestScreenMode(int mode);
    // For the window loops. The mode to apply now, or -1: a request (one for exclusive once it has rested a second, so
    // stepping through a menu does not switch the monitor at every step), or the other of window and fullscreen (F11).
    int takeScreenMode(bool isFullscreen, bool toggle);
    // The window's size for renderLines(), at most workWidth x workHeight with its shape kept; false: any size.
    bool resolutionWindowSize(int workWidth, int workHeight, int &width, int &height);
    // The monitor mode for renderLines() out of a monitor's modes: that many lines in the desktop's shape (640 x 480 for the
    // PS2's); false: none.
    struct ScreenSize { int width, height; };
    bool pickMonitorMode(const ScreenSize *modes, int count, ScreenSize desktop, ScreenSize &mode);
    // The window loop's frame cap, from any thread.
    void requestTargetFps(int fps);
    // RC: from any thread, ends the game as the window's close button does (Quit Game on the front end's main menu): the
    // window loop sees it at its next frame and stops the runtime.
    void requestQuit();
    bool quitRequested();
    // RC: what the program ends with, so that the launcher can tell the player why (launcher/main.cpp has the texts).
    enum ExitStatus : int
    {
        ExitOk = 0,
        ExitError = 1,        // an error in the log
        ExitNoGraphics = 3,   // neither Vulkan nor OpenGL 4.6
        ExitGraphicsLost = 4, // the graphics driver stopped or was reset
    };
    void fail(ExitStatus status); // from any thread: ends the game with it; the first one counts
    int exitStatus();
    // The window's swap interval (0 off, 1 v-sync, -1 adaptive: late swaps tear instead of waiting, where the driver
    // has GLX_EXT_swap_control_tear, else 1), applied by the window loop.
    void requestSwapInterval(int interval);
    // Variable refresh: the window loop presents each new picture when it is ready instead of at its own fixed rate.
    void setVariableRefresh(bool enabled);
    // The current monitor's refresh rate as the window loop last saw it (0 until then).
    int monitorRefreshHz();
    // RC: the window loop's frame cap as it is now (hostTargetFps: PS2X_REFRESH_HZ, the frame-rate setting). Main thread.
    int targetFrameRate();
    // RC: the host platform takes the newest picture for a present now (the window loop's V-Sync pacing). Main thread.
    void notePictureTaken();

    // RC: window-based render resolution (NOTES "Window-based render resolution and anti-aliasing"). The GS renderer
    // draws at the size the picture has in the window (or fullscreen), not at a multiple of the PS2's.
    // Anti-aliasing: off, FXAA (a post filter at the window's size), or supersampling (the picture rendered at 2x or 4x
    // the window's pixels, 1.41 or 2 per axis, and filtered down to it). From any thread; the renderer follows a change
    // at its next presents.
    enum AntiAliasing : int { AntiAliasingOff = 0, AntiAliasingFxaa, AntiAliasing2x, AntiAliasing4x, AntiAliasingCount };
    void setAntiAliasing(int mode);
    int antiAliasing();
    // The resolution: the lines a picture filling the window is drawn with. 0 the window's own (the default), else that many,
    // the picture's shape kept, and it is scaled up or down to the window. Below 0: the PS2's television picture, 640 across
    // and that many lines (-480; -512 in Europe).
    void setRenderLines(int lines);
    int renderLines();
    // The size the composed GS picture should have: the picture's place in the window, in the window's pixels, plus the
    // overscan crop (setOverscanCrop) around it, so that the part shown lands one to one on the window's pixels. False
    // until the window loop has laid a picture out (no window: the renderer keeps its default scale). A test aid,
    // PS2X_GS_HW_TARGET=<width>x<height>, asks for that size instead (to measure a resolution the monitor lacks).
    bool renderRequest(uint32_t &width, uint32_t &height);

    // RC (Vulkan R4): the window loop's layout, for a host platform that draws the picture itself (platform/vk_host.cpp).
    // Where the picture goes in a window of screenWidth x screenHeight (its units; pixelsPerUnit window pixels each):
    // the aspect setting's rectangle (the whole window with fit-to-window; 4:3 while setKeepFourThree is on), in whole
    // units and centred, and the composed picture's size that shows it one to one: the rectangle in pixels plus the
    // overscan crop on each side.
    struct PictureLayout
    {
        float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f; // window units
        int cropX = 0, cropY = 0, showWidth = 0, showHeight = 0, fullWidth = 0, fullHeight = 0; // pixels
        int screenWidth = 0, screenHeight = 0; // the window's, pixels
    };
    PictureLayout layoutPicture(float screenWidth, float screenHeight, float pixelsPerUnit);
    // Publishes a layout's full size as the render request (the raylib loop does it for its own window).
    void publishLayout(const PictureLayout &layout);
    // The fraction set by setOverscanCrop.
    float overscanCropFraction();
    // The same for the top and bottom: more while a picture with bars is shown (setKeepFourThree).
    float overscanCropFractionY();

    // RC: texture filtering (NOTES "Texture filtering options"). The overlay (text, HUD, menus: draws whose vertices
    // carry kOverlayQ as Q, written by the game's 2D sprite code) and the rest (the 3D world) each have their own.
    // Overlay: the game's filter, sharp bilinear (texel edges kept a screen pixel wide at any scale), or nearest.
    // World: the game's filter, nearest, or footprint sampling with up to 2, 4, 8 or 16 bilinear taps per pixel spread
    // over the pixel's footprint in the texture (an anisotropic filter without mip levels; only where the game asks
    // for bilinear). Render-target textures (the game's copies of the screen) keep the game's filter. From any thread.
    enum OverlayFilter : int { OverlayFilterOriginal = 0, OverlayFilterSharp, OverlayFilterNearest, OverlayFilterCount };
    enum WorldFilter : int { WorldFilterOriginal = 0, WorldFilterNearest, WorldFilterAniso2, WorldFilterAniso4, WorldFilterAniso8,
                             WorldFilterAniso16, WorldFilterCount };
    inline constexpr uint32_t kOverlayQ = 0x3f800001u; // 1.0's next float: Q of a marked overlay vertex
    void setTextureFilters(int overlay, int world);
    int overlayFilter();
    int worldFilter();
}
