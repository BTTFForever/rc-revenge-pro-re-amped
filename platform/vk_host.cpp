// RC_RENDERER=vk (renderer plan P0 step 3): the host window, input and presentation on SDL3 and the vendored RHI
// (third_party/ico_rhi, Vulkan) in place of the runtime's raylib window. Installed before main through the runtime's
// host platform hooks (third_party/ps2recomp/ps2xRuntime/include/ps2_host_platform.h); unset or RC_RENDERER=gs leaves
// the runtime exactly as it was. raylib's audio device keeps playing (it needs no window).
//
// What it does: one resizable SDL3 window with a Vulkan swapchain (RHI device on the discrete GPU when there is one);
// each host frame clears it and draws the emulated GS's displayed picture (the runtime's latched presentation frame,
// the same image the raylib window shows) letterboxed at the display's aspect. This is a stand-in until the native
// renderer (P1) draws the frame itself. Keyboard, mouse and up to four gamepads are read from SDL3 and answered in
// raylib's codes, so ps2_host_input.cpp's bindings (PS2X_BIND_*), pad scripts and recordings work unchanged.
//
// Switches: the RHI's own ICO_VK_* switches (ICO_VK_VALIDATION=1, ICO_VK_DEVICE=<index or name part>) apply.
//
// (Vulkan R1, 2026-12-08) The window at parity with the raylib window: the runtime's host loop paces it as the raylib
// loop (frame-rate setting, field grid, variable-refresh cap); the settings' V-Sync / adaptive / variable refresh are
// present modes (setPresentMode; RC_VK_VSYNC is gone), fullscreen from the settings and F11, the first
// size is the raylib window's, and "shot <name>" reads back the window as drawn (requestCapture / takeCapture).
//
// (Renderer plan P1 step 7 batch 5) RC_VK_PICTURE=native presents the native picture instead (render/live/live_host.h:
// the frame reader on the EE thread, the cycle's list, 3D and 2D, drawn through Gs2dVk). F7 switches
// between it and the emulated GS picture; the window title says which is shown. RC_VK_PRESENT_FILTER=nearest draws the
// native picture with nearest filtering (default linear, as the GS picture). Unset or "gs": exactly as before.
//
// (Vulkan R4, NOTES "Vulkan R4: picture features") The native picture is laid out as the raylib loop lays out the GS
// picture (ps2_host_display::layoutPicture: the aspect setting's rectangle in whole pixels, 4:3 while a movie or a
// startup screen is up, the overscan crop taken off each side: no black border), and that layout's full size is the
// render request the enhanced picture is drawn at (RC_VK_RESOLUTION, render/live/live_host.h). present_native.frag
// shows it: one to one when it has the size asked for, with FXAA or the supersampling resolve as the Anti-aliasing
// setting says, else scaled (the exact picture; a picture from before a resize; PS2X_GS_HW_TARGET).
//
// (Vulkan as the default, 2026-12-10; NOTES "Vulkan as the default") This host is the default: RC_RENDERER (vk or gs)
// picks the renderer for a run, else settings.ini's renderer= (vulkan or opengl; the Graphics page), else Vulkan. Not
// named by RC_RENDERER, Vulkan means the full native picture (RC_VK_PICTURE=native and RC_VK_READER=fast unless those
// are set); RC_RENDERER=vk keeps each RC_VK_* at its old default for the test scripts. When the window, the Vulkan
// instance, device or swapchain cannot be made (or, Vulkan not named by RC_RENDERER, the native renderer cannot run),
// open() takes everything down and withdraws the hooks: the runtime opens its raylib window and the emulated GS on
// OpenGL instead, settings.ini unchanged. RC_VK_TEST_FAIL=init|native fakes those failures (a test). The enhanced
// picture has the slow-GPU guard (platform/gpu_guard.h; RC_VK_GPU_GUARD=0 off).
#include "vr.h"
#include "xr.h"
#include "ps2_host_platform.h"
#include "runtime/ps2_display_options.h"

#include "../render/live/live_host.h"
#include "gs_off.h"
#include "gpu_guard.h"

#include "rhi.h"
#include "vk/rhi_vk.h"

#include "present_frag.h"
#include "present_native_frag.h"
#include "present_vert.h"
#include "runtime/ps2_crash_info.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

extern "C" const char __ImageBase; // the program's own headers (the linker's)

namespace
{
    // raylib's codes (raylib.h; GLFW's key numbers), kept here so this file does not need raylib's header.
    namespace rl
    {
        constexpr int KeySpace = 32, KeyApostrophe = 39, KeyComma = 44, KeyMinus = 45, KeyPeriod = 46, KeySlash = 47,
                      KeyZero = 48, KeySemicolon = 59, KeyEqual = 61, KeyA = 65, KeyLeftBracket = 91, KeyBackslash = 92,
                      KeyRightBracket = 93, KeyGrave = 96, KeyEscape = 256, KeyEnter = 257, KeyTab = 258,
                      KeyBackspace = 259, KeyInsert = 260, KeyDelete = 261, KeyRight = 262, KeyLeft = 263, KeyDown = 264,
                      KeyUp = 265, KeyPageUp = 266, KeyPageDown = 267, KeyHome = 268, KeyEnd = 269, KeyF1 = 290,
                      KeyLeftShift = 340, KeyLeftControl = 341, KeyLeftAlt = 342, KeyLeftSuper = 343,
                      KeyRightShift = 344, KeyRightControl = 345, KeyRightAlt = 346, KeyRightSuper = 347, KeyMenu = 348,
                      KeyCapsLock = 280, KeyScrollLock = 281, KeyNumLock = 282, KeyPrintScreen = 283, KeyPause = 284, KeyKp0 = 320,
                      KeyKpDecimal = 330, KeyKpDivide = 331, KeyKpMultiply = 332, KeyKpSubtract = 333, KeyKpAdd = 334, KeyKpEnter = 335,
                      KeyKpEqual = 336;
        constexpr int MouseLeft = 0, MouseRight = 1, MouseMiddle = 2;
        // GAMEPAD_BUTTON_*: 1..17 in this order; GAMEPAD_AXIS_*: 0..5
        enum : int
        {
            PadUnknown,
            PadLeftFaceUp,
            PadLeftFaceRight,
            PadLeftFaceDown,
            PadLeftFaceLeft,
            PadRightFaceUp,
            PadRightFaceRight,
            PadRightFaceDown,
            PadRightFaceLeft,
            PadLeftTrigger1,
            PadLeftTrigger2,
            PadRightTrigger1,
            PadRightTrigger2,
            PadMiddleLeft,
            PadMiddle,
            PadMiddleRight,
            PadLeftThumb,
            PadRightThumb,
        };
        constexpr int AxisLeftX = 0, AxisLeftY = 1, AxisRightX = 2, AxisRightY = 3, AxisLeftTrigger = 4, AxisRightTrigger = 5;
    }

    SDL_Scancode scancodeFor(int key)
    {
        if (key >= rl::KeyA && key < rl::KeyA + 26)
            return static_cast<SDL_Scancode>(SDL_SCANCODE_A + (key - rl::KeyA));
        if (key >= rl::KeyZero + 1 && key <= rl::KeyZero + 9)
            return static_cast<SDL_Scancode>(SDL_SCANCODE_1 + (key - rl::KeyZero - 1));
        if (key >= rl::KeyF1 && key < rl::KeyF1 + 12)
            return static_cast<SDL_Scancode>(SDL_SCANCODE_F1 + (key - rl::KeyF1));
        if (key >= rl::KeyKp0 + 1 && key <= rl::KeyKp0 + 9)
            return static_cast<SDL_Scancode>(SDL_SCANCODE_KP_1 + (key - rl::KeyKp0 - 1));
        switch (key)
        {
        case rl::KeyZero: return SDL_SCANCODE_0;
        case rl::KeySpace: return SDL_SCANCODE_SPACE;
        case rl::KeyApostrophe: return SDL_SCANCODE_APOSTROPHE;
        case rl::KeyComma: return SDL_SCANCODE_COMMA;
        case rl::KeyMinus: return SDL_SCANCODE_MINUS;
        case rl::KeyPeriod: return SDL_SCANCODE_PERIOD;
        case rl::KeySlash: return SDL_SCANCODE_SLASH;
        case rl::KeySemicolon: return SDL_SCANCODE_SEMICOLON;
        case rl::KeyEqual: return SDL_SCANCODE_EQUALS;
        case rl::KeyLeftBracket: return SDL_SCANCODE_LEFTBRACKET;
        case rl::KeyBackslash: return SDL_SCANCODE_BACKSLASH;
        case rl::KeyRightBracket: return SDL_SCANCODE_RIGHTBRACKET;
        case rl::KeyGrave: return SDL_SCANCODE_GRAVE;
        case rl::KeyEscape: return SDL_SCANCODE_ESCAPE;
        case rl::KeyEnter: return SDL_SCANCODE_RETURN;
        case rl::KeyTab: return SDL_SCANCODE_TAB;
        case rl::KeyBackspace: return SDL_SCANCODE_BACKSPACE;
        case rl::KeyInsert: return SDL_SCANCODE_INSERT;
        case rl::KeyDelete: return SDL_SCANCODE_DELETE;
        case rl::KeyRight: return SDL_SCANCODE_RIGHT;
        case rl::KeyLeft: return SDL_SCANCODE_LEFT;
        case rl::KeyDown: return SDL_SCANCODE_DOWN;
        case rl::KeyUp: return SDL_SCANCODE_UP;
        case rl::KeyPageUp: return SDL_SCANCODE_PAGEUP;
        case rl::KeyPageDown: return SDL_SCANCODE_PAGEDOWN;
        case rl::KeyHome: return SDL_SCANCODE_HOME;
        case rl::KeyEnd: return SDL_SCANCODE_END;
        case rl::KeyLeftShift: return SDL_SCANCODE_LSHIFT;
        case rl::KeyLeftControl: return SDL_SCANCODE_LCTRL;
        case rl::KeyLeftAlt: return SDL_SCANCODE_LALT;
        case rl::KeyLeftSuper: return SDL_SCANCODE_LGUI;
        case rl::KeyRightShift: return SDL_SCANCODE_RSHIFT;
        case rl::KeyRightControl: return SDL_SCANCODE_RCTRL;
        case rl::KeyRightAlt: return SDL_SCANCODE_RALT;
        case rl::KeyRightSuper: return SDL_SCANCODE_RGUI;
        case rl::KeyCapsLock: return SDL_SCANCODE_CAPSLOCK;
        case rl::KeyScrollLock: return SDL_SCANCODE_SCROLLLOCK;
        case rl::KeyNumLock: return SDL_SCANCODE_NUMLOCKCLEAR;
        case rl::KeyPrintScreen: return SDL_SCANCODE_PRINTSCREEN;
        case rl::KeyPause: return SDL_SCANCODE_PAUSE;
        case rl::KeyMenu: return SDL_SCANCODE_APPLICATION;
        case rl::KeyKp0: return SDL_SCANCODE_KP_0;
        case rl::KeyKpDecimal: return SDL_SCANCODE_KP_PERIOD;
        case rl::KeyKpDivide: return SDL_SCANCODE_KP_DIVIDE;
        case rl::KeyKpMultiply: return SDL_SCANCODE_KP_MULTIPLY;
        case rl::KeyKpSubtract: return SDL_SCANCODE_KP_MINUS;
        case rl::KeyKpAdd: return SDL_SCANCODE_KP_PLUS;
        case rl::KeyKpEnter: return SDL_SCANCODE_KP_ENTER;
        case rl::KeyKpEqual: return SDL_SCANCODE_KP_EQUALS;
        default: return SDL_SCANCODE_UNKNOWN;
        }
    }

    constexpr int kMaxGamepads = 4; // raylib's MAX_GAMEPADS

    struct Host
    {
        SDL_Window *window = nullptr;
        bool vsync = true;
        bool closeRequested = false;
        std::array<bool, SDL_SCANCODE_COUNT> keys{};
        std::array<bool, SDL_SCANCODE_COUNT> previousKeys{};
        uint32_t mouseButtons = 0u;
        uint32_t previousMouseButtons = 0u;
        float mouseX = 0.0f, mouseY = 0.0f;
        bool mouseCaptured = false;
        bool cursorHidden = false;    // the pointer, put away while the mouse rests (restCursor)
        uint64_t mouseMovedAt = 0;    // SDL_GetTicks of the last motion or click
        // raylib numbers gamepads by GLFW joystick slot: the lowest free one at connection.
        std::array<SDL_Gamepad *, kMaxGamepads> gamepads{};

        // presentation
        bool gpuReady = false;
        RhiBindGroupLayout layouts[3]{};
        RhiShader vertex{}, fragment{};
        RhiPipeline pipeline{};
        RhiSampler sampler{};
        RhiSampler nearest{}; // RC_VK_PRESENT_FILTER=nearest (native picture only)
        bool presentNearest = false;
        RhiTexture picture{};
        uint32_t pictureWidth = 0u, pictureHeight = 0u;
        bool pictureFilled = false; // in SHADER_READ with a picture in it
        std::array<RhiBuffer, RHI_FRAMES_IN_FLIGHT> upload{};
        std::array<uint64_t, RHI_FRAMES_IN_FLIGHT> uploadSize{};
        uint64_t presents = 0u, uploads = 0u, skipped = 0u;

        // RC_VK_PICTURE=native (step 7 batch 5)
        bool native = false;     // the live 2D renderer is running
        bool showNative = false; // F7 toggles
        uint32_t f7Presses = 0;  // F7 key-down events (not repeats) since the last present
        bool nativeShown = false; // the last present showed the native picture
        uint64_t nativeCycle = 0; // the display cycle of the native picture last shown (0: none)
        std::string title;
        // (Vulkan R4) The native picture's own pass: present_native.frag, its parameters a uniform buffer a frame slot.
        RhiBindGroupLayout nativeLayouts[3]{};
        RhiShader nativeFragment{};
        RhiPipeline nativePipeline{};
        std::array<RhiBuffer, RHI_FRAMES_IN_FLIGHT> nativeParams{}; // two blocks: the window's, the headset's flat screen's
        uint32_t paramStride = 256u;
        int lastMode[2] = {-1, -1};

        // (VR_DESIGN.md) The headset's flat screen, drawn here and copied into it (xr.h), and what it was last given.
        RhiPipeline flatPipeline{};
        RhiTexture flat{};
        bool flatDrawn = false, headsetRunning = false, headsetEyes = false;
        uint64_t headsetCycle = 0;

        // (Vulkan R1) The settings' V-Sync and variable refresh as a present mode (setPresentMode).
        int swapInterval = 1;
        bool variableRefresh = false, fifoRelaxed = false;
        // A screenshot of the window as presented (requestCapture / takeCapture).
        bool captureWanted = false, captureReady = false;
        std::vector<uint8_t> capture;
        int captureWidth = 0, captureHeight = 0;
        int displayId = 0;

        // (Vulkan as the default) The renderer was not named by RC_RENDERER (settings.ini or the default): any failure to
        // start the native picture falls back to OpenGL.
        bool fullDefault = false;
        // The slow-GPU guard (the enhanced picture only).
        rc::guard::GpuGuard guard;
    };

    Host g_host;

    RhiShader makeShader(RhiShaderStage stage, const uint32_t *code, size_t size, const char *name)
    {
        RhiShaderDesc desc{};
        desc.stage = stage;
        desc.bytecode = code;
        desc.bytecodeSize = size;
        desc.entryPoint = "main";
        desc.debugName = name;
        return rhi_create_shader(&desc);
    }

    bool createGpuObjects()
    {
        static const RhiBindSlot pictureSlots[2] = {{1u, RHI_BIND_SAMPLED_TEXTURE, 1u << RHI_STAGE_FRAGMENT},
                                                    {1u, RHI_BIND_SAMPLER, 1u << RHI_STAGE_FRAGMENT}};
        const RhiBindGroupLayoutDesc group0{nullptr, 0u, "present group0"};
        const RhiBindGroupLayoutDesc group1{nullptr, 0u, "present group1"};
        const RhiBindGroupLayoutDesc group2{pictureSlots, 2u, "present picture"};
        Host &h = g_host;
        h.layouts[0] = rhi_create_bind_group_layout(&group0);
        h.layouts[1] = rhi_create_bind_group_layout(&group1);
        h.layouts[2] = rhi_create_bind_group_layout(&group2);
        h.vertex = makeShader(RHI_STAGE_VERTEX, spv_present_vert, sizeof(spv_present_vert), "present.vert");
        h.fragment = makeShader(RHI_STAGE_FRAGMENT, spv_present_frag, sizeof(spv_present_frag), "present.frag");
        RhiSamplerDesc samplerDesc{};
        samplerDesc.mag = samplerDesc.min = samplerDesc.mip = RHI_FILTER_LINEAR;
        samplerDesc.s = samplerDesc.t = RHI_WRAP_CLAMP;
        samplerDesc.maxAnisotropy = 1.0f;
        h.sampler = rhi_create_sampler(&samplerDesc);
        samplerDesc.mag = samplerDesc.min = samplerDesc.mip = RHI_FILTER_NEAREST;
        h.nearest = rhi_create_sampler(&samplerDesc);
        RhiPipelineDesc desc{};
        desc.vertex = h.vertex;
        desc.fragment = h.fragment;
        desc.layouts = h.layouts;
        desc.layoutCount = 3u;
        desc.topology = RHI_TOPO_TRIANGLE_LIST;
        desc.cullNone = true;
        desc.blend[0].enable = false;
        desc.blend[0].writeMask = 0xFu;
        desc.colorFormats[0] = rhi_swapchain_format();
        desc.colorCount = 1u;
        desc.depthFormat = RHI_FMT_UNKNOWN;
        desc.debugName = "present";
        h.pipeline = rhi_create_pipeline(&desc);
        if (rc::live::nativeEnabled())
        {
            // (Vulkan R4) The native picture's pass: group 0 holds the parameters, group 2 the picture as before.
            static const RhiBindSlot paramSlots[1] = {{0u, RHI_BIND_UNIFORM_BUFFER, 1u << RHI_STAGE_FRAGMENT}};
            const RhiBindGroupLayoutDesc params{paramSlots, 1u, "present native parameters"};
            h.nativeLayouts[0] = rhi_create_bind_group_layout(&params);
            h.nativeLayouts[1] = h.layouts[1];
            h.nativeLayouts[2] = h.layouts[2];
            h.nativeFragment = makeShader(RHI_STAGE_FRAGMENT, spv_present_native_frag, sizeof(spv_present_native_frag), "present_native.frag");
            desc.fragment = h.nativeFragment;
            desc.layouts = h.nativeLayouts;
            desc.debugName = "present native";
            h.nativePipeline = rhi_create_pipeline(&desc);
            if (rc::xr::attached())
            {
                desc.colorFormats[0] = RHI_FMT_RGBA8_UNORM;
                desc.debugName = "present headset";
                h.flatPipeline = rhi_create_pipeline(&desc);
                RhiTextureDesc td{};
                rc::xr::flatSize(td.width, td.height);
                td.mipLevels = 1u;
                td.format = RHI_FMT_RGBA8_UNORM;
                td.usage = RHI_TEX_RENDER_TARGET | RHI_TEX_COPY_SRC | RHI_TEX_SAMPLED;
                td.debugName = "headset flat screen";
                h.flat = rhi_create_texture(&td);
                if (!h.flatPipeline.id || !h.flat.id)
                    return false;
            }
            const RhiLimits *lim = rhi_limits();
            h.paramStride = static_cast<uint32_t>(std::max<uint64_t>(256u, lim ? lim->uniformAlign : 256u));
            for (RhiBuffer &b : h.nativeParams)
            {
                const RhiBufferDesc bd{h.paramStride * 2u, RHI_BUF_UNIFORM, RHI_MEM_UPLOAD, "present native parameters"};
                b = rhi_create_buffer(&bd);
            }
            if (!h.nativeLayouts[0].id || !h.nativeFragment.id || !h.nativePipeline.id || !h.nativeParams[0].id || !h.nativeParams[RHI_FRAMES_IN_FLIGHT - 1].id)
                return false;
        }
        return h.layouts[0].id && h.layouts[1].id && h.layouts[2].id && h.vertex.id && h.fragment.id && h.sampler.id &&
               h.pipeline.id;
    }

    void destroyGpuObjects()
    {
        Host &h = g_host;
        rhi_wait_idle();
        for (RhiBuffer &buffer : h.upload)
            if (buffer.id)
                rhi_destroy_buffer(buffer);
        if (h.picture.id)
            rhi_destroy_texture(h.picture);
        if (h.pipeline.id)
            rhi_destroy_pipeline(h.pipeline);
        if (h.vertex.id)
            rhi_destroy_shader(h.vertex);
        if (h.fragment.id)
            rhi_destroy_shader(h.fragment);
        for (RhiBuffer &buffer : h.nativeParams)
            if (buffer.id)
                rhi_destroy_buffer(buffer);
        if (h.nativePipeline.id)
            rhi_destroy_pipeline(h.nativePipeline);
        if (h.flatPipeline.id)
            rhi_destroy_pipeline(h.flatPipeline);
        if (h.flat.id)
            rhi_destroy_texture(h.flat);
        if (h.nativeFragment.id)
            rhi_destroy_shader(h.nativeFragment);
        if (h.nativeLayouts[0].id)
            rhi_destroy_bind_group_layout(h.nativeLayouts[0]);
        if (h.sampler.id)
            rhi_destroy_sampler(h.sampler);
        if (h.nearest.id)
            rhi_destroy_sampler(h.nearest);
        for (RhiBindGroupLayout &layout : h.layouts)
            if (layout.id)
                rhi_destroy_bind_group_layout(layout);
    }

    // The title is the raylib window's; RC_VK_PICTURE=native adds a note while F7 shows the emulated GS picture instead.
    void updateTitle()
    {
        Host &h = g_host;
        if (!h.window || !rc::live::nativeEnabled())
            return;
        const std::string t = h.title + (h.showNative ? "" : " [emulated GS picture; F7: native]");
        SDL_SetWindowTitle(h.window, t.c_str());
    }

    int refreshHzOf(SDL_DisplayID display)
    {
        const SDL_DisplayMode *mode = display ? SDL_GetCurrentDisplayMode(display) : nullptr;
        return mode && mode->refresh_rate > 0.0f ? static_cast<int>(std::lround(mode->refresh_rate)) : 0;
    }

    bool testFail(const char *what)
    {
        const char *v = std::getenv("RC_VK_TEST_FAIL");
        return v && std::string_view(v) == what;
    }

    // (Vulkan as the default) Vulkan could not start: the hooks are withdrawn so the runtime opens its raylib window and
    // the emulated GS on OpenGL (ps2_runtime.cpp, initialize). The native reader leaves the capture, the emulated GS and
    // VU1 come back. settings.ini is not touched: the next start tries Vulkan again.
    bool fallBackToOpenGl(const char *why)
    {
        std::fprintf(stderr, "[vk-host] Vulkan could not start (%s): this run falls back to OpenGL (the emulated GS); settings.ini is "
                             "unchanged, so the next start tries Vulkan again (Graphics > Renderer: OpenGL stays on OpenGL)\n", why);
        rc::live::uninstall();
        rc::gsoff::revert();
        ps2_host_platform::install(nullptr);
        return false;
    }

    // Takes down what open() made after rhi_init (the presentation objects, the device, the window), before a fallback.
    void takeDown()
    {
        Host &h = g_host;
        if (rc::live::nativeEnabled())
            rc::live::destroyGpu();
        rc::xr::detach();
        destroyGpuObjects();
        rhi_shutdown();
        rc::xr::stop();
        if (h.window)
            SDL_DestroyWindow(h.window);
        h.window = nullptr;
        h.gpuReady = false;
        SDL_Quit();
    }

    // The pipelines the driver made, kept for the next start (rhi_set_pipeline_cache_path; RC_VK_PIPELINE_CACHE=0: not).
    // One file a build, named by its link time: the RHI drops those of other builds.
    std::string pipelineCacheFile()
    {
        const char *on = std::getenv("RC_VK_PIPELINE_CACHE"), *folder = std::getenv("PS2X_GS_SHADER_CACHE_DIR");
        if ((on && *on == '0') || !folder || !*folder)
            return {};
        const auto *image = reinterpret_cast<const unsigned char *>(&__ImageBase);
        uint32_t header = 0, stamp = 0, size = 0;
        std::memcpy(&header, image + 0x3C, 4);          // IMAGE_DOS_HEADER.e_lfanew
        std::memcpy(&stamp, image + header + 8, 4);     // IMAGE_FILE_HEADER.TimeDateStamp
        std::memcpy(&size, image + header + 0x50, 4);   // IMAGE_OPTIONAL_HEADER64.SizeOfImage
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        char name[64];
        std::snprintf(name, sizeof name, "/pipelines-%08x%08x.vkcache", stamp, size);
        return std::string(folder) + name;
    }

    bool open(const char *title)
    {
        Host &h = g_host;
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        {
            std::fprintf(stderr, "[vk-host] SDL_Init: %s\n", SDL_GetError());
            return fallBackToOpenGl("SDL could not start its video");
        }
        // (Vulkan R1) The raylib window's first size (the settings' aspect at 720 lines, PS2X_WINDOW_SIZE, else 640x480).
        const int width = ps2_host_platform::g_initialWidth > 0 ? ps2_host_platform::g_initialWidth : 640;
        const int height = ps2_host_platform::g_initialHeight > 0 ? ps2_host_platform::g_initialHeight : 480;
        h.window = SDL_CreateWindow(title ? title : "PS2", width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
        if (!h.window)
        {
            std::fprintf(stderr, "[vk-host] SDL_CreateWindow: %s\n", SDL_GetError());
            SDL_Quit();
            return fallBackToOpenGl("no Vulkan window: no Vulkan loader or driver");
        }
        // V-Sync on until the host loop hands over the settings' mode (setPresentMode, the loop's first frame).
        h.vsync = true;
        RhiDeviceDesc device{};
        device.sdlWindow = h.window;
        device.vsync = h.vsync;
        device.debugLayers = false; // ICO_VK_VALIDATION=1 asks for the layer
        device.appName = "rc_revenge_pro";
        const std::string cache = pipelineCacheFile();
        rhi_set_pipeline_cache_path(cache.c_str());
        const bool fakeInitFailure = testFail("init");
        // (VR_DESIGN.md) The headset's runtime makes the device; should that fail, the game's own way.
        const bool headset = !fakeInitFailure && rc::vr::wanted() && rc::live::nativeEnabled() && rc::xr::start();
        bool made = !fakeInitFailure && rhi_init(&device);
        if (!made && headset)
        {
            std::fprintf(stderr, "[vk-host] no device through the headset: without it\n");
            rc::xr::stop();
            made = rhi_init(&device);
        }
        else if (headset)
            rc::xr::attach();
        if (!made)
        {
            std::fprintf(stderr, "[vk-host] rhi_init failed%s\n", fakeInitFailure ? " (RC_VK_TEST_FAIL=init: not tried)" : "");
            SDL_DestroyWindow(h.window);
            h.window = nullptr;
            SDL_Quit();
            return fallBackToOpenGl(fakeInitFailure ? "RC_VK_TEST_FAIL=init" : "no Vulkan instance, device or swapchain");
        }
        h.gpuReady = createGpuObjects();
        h.title = title ? title : "PS2";
        if (rc::live::nativeEnabled())
        {
            std::string why;
            if (testFail("native"))
                why = "RC_VK_TEST_FAIL=native";
            else
                h.native = h.gpuReady && rc::live::createGpu(&why);
            if (!h.native && h.fullDefault)
            {
                // (Vulkan as the default) Not named by RC_RENDERER: OpenGL rather than the emulated GS in this window.
                const std::string reason = "the native renderer cannot run here: " + (why.empty() ? std::string("presentation objects failed") : why);
                takeDown();
                return fallBackToOpenGl(reason.c_str());
            }
            if (!h.native)
            {
                std::fprintf(stderr, "[vk-host] RC_VK_PICTURE=native: the native renderer cannot run here (%s); showing the emulated GS picture\n",
                             why.empty() ? "presentation objects failed" : why.c_str());
                rc::gsoff::revert(); // (R2) the emulated GS was off: the default backend from its first call on
            }
            h.showNative = h.native;
            const char *filter = std::getenv("RC_VK_PRESENT_FILTER");
            h.presentNearest = filter && std::string_view(filter) == "nearest";
            updateTitle();
            // (Vulkan as the default) The slow-GPU guard: the enhanced picture with GPU timestamps, unless RC_VK_GPU_GUARD=0.
            const char *guard = std::getenv("RC_VK_GPU_GUARD");
            const char *slow = std::getenv("RC_VK_GPU_GUARD_TEST_SLOW");
            const double slowMs = slow && *slow ? std::atof(slow) : 0.0;
            const bool off = guard && std::string_view(guard) == "0";
            const bool on = h.native && rc::live::enhanced() && rhi_timestamps_supported() && !off;
            h.guard.configure(on, slowMs);
            if (h.native && rc::live::enhanced())
                std::fprintf(stderr, "[vk-guard] %s\n",
                             on ? "on: anti-aliasing, then the render scale, step down while the GPU takes over 90% of the frame time, and back "
                                  "up to the settings when it has room (RC_VK_GPU_GUARD=0: off)"
                                : off ? "off (RC_VK_GPU_GUARD=0)" : "off (the device has no timestamps)");
            if (on && h.guard.slowMsPerMegapixel() > 0.0)
                std::fprintf(stderr, "[vk-guard] RC_VK_GPU_GUARD_TEST_SLOW=%.2f: a slower GPU is played (that many ms more for each list "
                                     "and million target pixels, waited for in the frame)\n", h.guard.slowMsPerMegapixel());
        }
        h.displayId = static_cast<int>(SDL_GetDisplayForWindow(h.window));
        {
            char gpu[512];
            const RhiLimits *lim = rhi_limits();
            std::snprintf(gpu, sizeof gpu, "%s; %s", rhi_adapter_name(), lim && lim->driverText ? lim->driverText : "driver unknown");
            ps2x::crashinfo::set(ps2x::crashinfo::g_gpu, gpu);
            ps2x::crashinfo::set(ps2x::crashinfo::g_renderer, "Vulkan");
        }
        std::fprintf(stderr, "[vk-host] SDL %d.%d.%d (%s), adapter \"%s\", swapchain format %d, present mode %s, window %dx%d on display %d (%d Hz)%s\n",
                     SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()),
                     SDL_VERSIONNUM_MICRO(SDL_GetVersion()), SDL_GetCurrentVideoDriver(), rhi_adapter_name(),
                     static_cast<int>(rhi_swapchain_format()), rhi_present_mode_name(), width, height, h.displayId,
                     refreshHzOf(static_cast<SDL_DisplayID>(h.displayId)), h.gpuReady ? "" : "; presentation objects failed, clearing only");
        return true;
    }

    void close()
    {
        Host &h = g_host;
        if (!h.window)
            return;
        if (rc::live::nativeEnabled())
        {
            rc::live::report();
            h.guard.report();
            rc::live::destroyGpu();
        }
        rc::xr::detach();
        destroyGpuObjects();
        const uint32_t errors = rhi_vk_validation_error_count();
        const uint32_t warnings = rhi_vk_validation_warning_count();
        const bool layer = rhi_vk_validation_layer_loaded();
        rhi_shutdown();
        rc::xr::stop();
        for (SDL_Gamepad *&pad : h.gamepads)
        {
            if (pad)
                SDL_CloseGamepad(pad);
            pad = nullptr;
        }
        SDL_DestroyWindow(h.window);
        h.window = nullptr;
        SDL_Quit();
        std::fprintf(stderr, "[vk-host] closed: %llu presents, %llu picture uploads, %llu skipped; %u validation error(s), %u warning(s)%s\n",
                     static_cast<unsigned long long>(h.presents), static_cast<unsigned long long>(h.uploads),
                     static_cast<unsigned long long>(h.skipped), errors, warnings,
                     layer ? "" : " (no validation layer)");
    }

    void addGamepad(SDL_JoystickID id)
    {
        Host &h = g_host;
        for (SDL_Gamepad *pad : h.gamepads)
            if (pad && SDL_GetGamepadID(pad) == id)
                return;
        for (int i = 0; i < kMaxGamepads; ++i)
        {
            if (!h.gamepads[i])
            {
                h.gamepads[i] = SDL_OpenGamepad(id);
                if (h.gamepads[i])
                    std::fprintf(stderr, "[vk-host] gamepad %d: %s\n", i, SDL_GetGamepadName(h.gamepads[i]));
                return;
            }
        }
    }

    void removeGamepad(SDL_JoystickID id)
    {
        for (SDL_Gamepad *&pad : g_host.gamepads)
        {
            if (pad && SDL_GetGamepadID(pad) == id)
            {
                SDL_CloseGamepad(pad);
                pad = nullptr;
            }
        }
    }

    // The mouse pointer is put away once the mouse has rested for two seconds over a game that has the keyboard, and is back
    // with the first motion or click. (Captured, SDL hides it itself.)
    void restCursor()
    {
        Host &h = g_host;
        const uint64_t now = SDL_GetTicks();
        if (h.mouseX != 0.0f || h.mouseY != 0.0f || h.mouseButtons != 0u || h.mouseMovedAt == 0)
            h.mouseMovedAt = now;
        const bool rest = !h.mouseCaptured && now - h.mouseMovedAt > 2000u && SDL_GetKeyboardFocus() == h.window;
        if (rest == h.cursorHidden)
            return;
        h.cursorHidden = rest;
        static bool said = false;
        if (rest && !said)
        {
            std::fprintf(stderr, "[vk-host] mouse at rest: pointer hidden until it moves\n");
            said = true;
        }
        if (rest)
            SDL_HideCursor();
        else
            SDL_ShowCursor();
    }

    bool pumpEvents()
    {
        Host &h = g_host;
        h.previousKeys = h.keys;
        h.previousMouseButtons = h.mouseButtons;
        h.mouseX = h.mouseY = 0.0f;
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            switch (event.type)
            {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                h.closeRequested = true;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                h.mouseX += event.motion.xrel;
                h.mouseY += event.motion.yrel;
                break;
            case SDL_EVENT_KEY_DOWN:
                // RC_VK_PICTURE=native's toggle: an F7 key-down event (not a repeat), named with its keyboard, so a press
                // can be told from a stray one (the keyboard state can change across a focus change).
                if (h.native && event.key.scancode == SDL_SCANCODE_F7 && !event.key.repeat)
                {
                    ++h.f7Presses;
                    const char *kb = SDL_GetKeyboardNameForID(event.key.which);
                    std::fprintf(stderr, "[vk-host] F7 key down (keyboard %u \"%s\")\n", static_cast<unsigned>(event.key.which), kb ? kb : "?");
                }
                if (event.key.scancode == SDL_SCANCODE_F8 && !event.key.repeat)
                    rc::xr::recentre();
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                addGamepad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                removeGamepad(event.gdevice.which);
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                std::fprintf(stderr, "[vk-host] keyboard focus %s\n", event.type == SDL_EVENT_WINDOW_FOCUS_GAINED ? "gained" : "lost");
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                if (event.window.data1 > 0 && event.window.data2 > 0)
                {
                    rhi_resize_swapchain(static_cast<uint32_t>(event.window.data1), static_cast<uint32_t>(event.window.data2), h.vsync);
                    std::fprintf(stderr, "[vk-host] window %dx%d pixels: swapchain made again (%s)\n", event.window.data1,
                                 event.window.data2, rhi_present_mode_name());
                }
                break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
                // (Vulkan R1) A move to another monitor: its rate reaches the loop's monitorRefreshHz (the VRR cap).
                h.displayId = static_cast<int>(SDL_GetDisplayForWindow(h.window));
                std::fprintf(stderr, "[vk-host] window moved to display %d (%d Hz)\n", h.displayId,
                             refreshHzOf(static_cast<SDL_DisplayID>(h.displayId)));
                break;
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                std::fprintf(stderr, "[vk-host] %s\n", event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ? "fullscreen" : "windowed");
                break;
            default:
                break;
            }
        }
        int count = 0;
        const bool *state = SDL_GetKeyboardState(&count);
        for (int i = 0; i < SDL_SCANCODE_COUNT; ++i)
            h.keys[i] = i < count && state[i];
        h.mouseButtons = SDL_GetMouseState(nullptr, nullptr);
        restCursor();
        return !h.closeRequested;
    }

    bool windowMinimized() { return g_host.window && (SDL_GetWindowFlags(g_host.window) & SDL_WINDOW_MINIMIZED) != 0; }
    // (VR_DESIGN.md) The headset shows the game whatever its window does.
    bool minimized() { return !rc::xr::running() && windowMinimized(); }
    bool focused() { return rc::xr::focused() || (g_host.window && SDL_GetKeyboardFocus() == g_host.window); }
    bool ownClock() { return rc::xr::running(); }

    void windowSize(int *width, int *height)
    {
        *width = *height = 0;
        if (g_host.window)
            SDL_GetWindowSize(g_host.window, width, height);
    }

    // The window as a ps2_host_display::ScreenMode at the resolution asked for (renderLines). SDL gives the monitor its own mode
    // back while an exclusive window is minimised (it is when it loses the focus) and at the end.
    void setScreenMode(int mode)
    {
        namespace D = ps2_host_display;
        SDL_Window *window = g_host.window;
        if (!window)
            return;
        const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
        SDL_DisplayMode exclusive{};
        if (mode == D::ScreenExclusive)
        {
            const SDL_DisplayMode *desktop = SDL_GetDesktopDisplayMode(display);
            int count = 0;
            SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &count);
            std::vector<D::ScreenSize> sizes;
            for (int i = 0; modes && i < count; ++i)
                sizes.push_back({modes[i]->w, modes[i]->h});
            SDL_free(modes);
            D::ScreenSize size{};
            if (!desktop || !D::pickMonitorMode(sizes.data(), static_cast<int>(sizes.size()), {desktop->w, desktop->h}, size) ||
                !SDL_GetClosestFullscreenDisplayMode(display, size.width, size.height, desktop->refresh_rate, false, &exclusive))
            {
                std::fprintf(stderr, "[screen] the monitor has no mode of %d lines in its own shape: borderless, the picture scaled\n", std::abs(D::renderLines()));
                mode = D::ScreenBorderless;
            }
        }
        if (mode == D::ScreenWindow)
        {
            SDL_SetWindowFullscreen(window, false);
            SDL_SyncWindow(window);
            SDL_Rect work{};
            int top = 0, left = 0, bottom = 0, right = 0, w = 0, h = 0;
            SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right);
            if (SDL_GetDisplayUsableBounds(display, &work) && D::resolutionWindowSize(work.w - left - right, work.h - top - bottom, w, h))
            {
                if (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED)
                    SDL_RestoreWindow(window);
                SDL_SetWindowSize(window, w, h);
                SDL_SetWindowPosition(window, work.x + (work.w - w) / 2, work.y + top + std::max(0, (work.h - top - bottom - h) / 2));
            }
        }
        else
        {
            SDL_SetWindowFullscreenMode(window, mode == D::ScreenExclusive ? &exclusive : nullptr); // null: the desktop's mode
            SDL_SetWindowFullscreen(window, true);
            if (mode == D::ScreenExclusive)
                std::fprintf(stderr, "[screen] exclusive fullscreen: the monitor at %dx%d, %.0f Hz\n", exclusive.w, exclusive.h, exclusive.refresh_rate);
        }
        SDL_SyncWindow(window); // the window's flags say the new state before the loop asks again
    }

    bool fullscreen() { return g_host.window && (SDL_GetWindowFlags(g_host.window) & SDL_WINDOW_FULLSCREEN) != 0; }

    // (Vulkan R1) The settings' V-Sync and variable refresh as Vulkan present modes, as the DXGI path presents
    // (ps2_dxgi_present.cpp): V-Sync on FIFO (with or without variable refresh: the screen still follows the pictures
    // under VRR); off IMMEDIATE (MAILBOX where the surface lacks it); adaptive FIFO_RELAXED (a late picture tears instead
    // of waiting a refresh; FIFO where not offered), and with variable refresh IMMEDIATE (the DXGI path's tearing present).
    void setPresentMode(int swapInterval, bool variableRefresh)
    {
        Host &h = g_host;
        const bool free = rc::xr::running(); // the headset's clock paces the pictures: the window waits for nothing
        const bool vsync = !free && (swapInterval > 0 || (swapInterval < 0 && !variableRefresh));
        const bool relaxed = !free && swapInterval < 0 && !variableRefresh;
        const bool changed = vsync != h.vsync || relaxed != h.fifoRelaxed;
        h.swapInterval = swapInterval;
        h.variableRefresh = variableRefresh;
        h.vsync = vsync;
        h.fifoRelaxed = relaxed;
        if (!h.window || !changed)
            return;
        rhi_prefer_fifo_relaxed(relaxed);
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(h.window, &pw, &ph);
        if (pw > 0 && ph > 0)
            rhi_resize_swapchain(static_cast<uint32_t>(pw), static_cast<uint32_t>(ph), vsync);
        std::fprintf(stderr, "[vk-host] V-Sync %s, variable refresh %s: present mode %s\n",
                     swapInterval > 0 ? "on" : swapInterval < 0 ? "adaptive" : "off", variableRefresh ? "on" : "off", rhi_present_mode_name());
    }

    const char *presentModeName() { return rhi_present_mode_name(); }

    int monitorRefreshHz() { return rc::vr::headsetHz() > 0 ? rc::vr::headsetHz() : g_host.window ? refreshHzOf(SDL_GetDisplayForWindow(g_host.window)) : 0; }

    uint64_t pictureSequence() { return g_host.nativeCycle; }

    void requestCapture()
    {
        g_host.captureWanted = true;
        g_host.captureReady = false;
    }

    bool takeCapture(std::vector<uint8_t> &rgba, int &width, int &height)
    {
        Host &h = g_host;
        if (!h.captureReady)
            return false;
        h.captureReady = false;
        rgba.swap(h.capture);
        h.capture.clear();
        width = h.captureWidth;
        height = h.captureHeight;
        return true;
    }

    // What a frame shows: the native picture (rows [0, height) of a texHeight-row texture) or the emulated GS picture;
    // texture id 0: nothing (black).
    struct Shown
    {
        RhiTexture texture{};
        RhiTexture right{}; // (VR_DESIGN.md) the right eye's picture, shown beside texture, the left one's
        float texWidth = 0.0f;
        bool native = false;
        uint32_t height = 0u, texHeight = 0u;
        float aspect = 0.0f;
        // (Vulkan R4) the native picture: its part of the texture in texels, the supersampling factor asked for, FXAA
        float pictureWidth = 0.0f, pictureHeight = 0.0f, supersample = 1.0f;
        bool fxaa = false;
    };

    // (Vulkan R4) The native picture into the window (present_native.frag): where the raylib loop puts the GS picture
    // (ps2_host_display::layoutPicture), the overscan crop taken off. One to one when the picture has the size the
    // layout asks for (the enhanced picture; FXAA runs there), the supersampling resolve when it was drawn larger by
    // the anti-aliasing factor, else bilinear with the crop as a fraction of the picture (the exact picture, a picture
    // from before a resize, a PS2X_GS_HW_TARGET size, a lower Resolution setting; with FXAA when that is on).
    // `headset`: into the headset's flat screen instead.
    void drawNative(RhiCommandList cl, uint32_t targetWidth, uint32_t targetHeight, const Shown &s, bool headset)
    {
        Host &h = g_host;
        const uint32_t block = headset ? h.paramStride : 0u;
        const ps2_host_display::PictureLayout layout =
            ps2_host_display::layoutPicture(static_cast<float>(targetWidth), static_cast<float>(targetHeight), 1.0f);
        const float crop = std::clamp(ps2_host_display::overscanCropFraction(), 0.0f, 0.25f);
        const float cropY = std::clamp(ps2_host_display::overscanCropFractionY(), 0.0f, 0.25f);
        const float pw = s.pictureWidth, ph = s.pictureHeight, k = s.supersample;
        float src[4] = {pw * crop, ph * cropY, pw * (1.0f - 2.0f * crop), ph * (1.0f - 2.0f * cropY)};
        int mode = 0;
        const bool sized = std::fabs(pw - static_cast<float>(layout.fullWidth) * k) < 0.75f && std::fabs(ph - static_cast<float>(layout.fullHeight) * k) < 0.75f;
        if (sized)
        {
            src[0] = static_cast<float>(layout.cropX) * k;
            src[1] = static_cast<float>(layout.cropY) * k;
            src[2] = static_cast<float>(layout.showWidth) * k;
            src[3] = static_cast<float>(layout.showHeight) * k;
            mode = k > 1.0f ? 3 : s.fxaa ? 2 : 1;
        }
        else if ((k > 1.0f || src[2] > layout.width * 1.01f) && src[2] >= layout.width && src[3] >= layout.height)
            mode = 3; // drawn larger than shown: anti-aliasing, or a Resolution above the window's
        else if (s.fxaa)
            mode = 4;
        if (mode != h.lastMode[headset])
        {
            static const char *const kModes[5] = {"scaled (bilinear)", "one to one", "one to one with FXAA", "supersampling resolve", "scaled with FXAA"};
            std::fprintf(stderr, "[vk-host] native picture %.1fx%.1f shown %s: source %.1f,%.1f %.1fx%.1f at %.0f,%.0f %.0fx%.0f in %s%ux%u\n", pw, ph,
                         kModes[mode], src[0], src[1], src[2], src[3], layout.x, layout.y, layout.width, layout.height, headset ? "the headset's " : "", targetWidth, targetHeight);
            h.lastMode[headset] = mode;
        }
        const uint32_t slot = rhi_frame_slot();
        float *params = static_cast<float *>(rhi_map_buffer(h.nativeParams[slot]));
        if (!params)
            return;
        const float values[12] = {src[0], src[1], src[2], src[3], layout.x, layout.y, layout.width, layout.height, static_cast<float>(mode), 0.0f, 0.0f, 0.0f};
        std::memcpy(params + block / sizeof(float), values, sizeof values);
        rhi_unmap_buffer(h.nativeParams[slot]);
        const RhiViewport viewport{0.0f, 0.0f, static_cast<float>(targetWidth), static_cast<float>(targetHeight), 0.0f, 1.0f};
        rhi_cmd_set_viewport(cl, &viewport);
        const int32_t sx = std::clamp(static_cast<int32_t>(layout.x), 0, static_cast<int32_t>(targetWidth)),
                      sy = std::clamp(static_cast<int32_t>(layout.y), 0, static_cast<int32_t>(targetHeight));
        const RhiRect scissor{sx, sy, std::min<uint32_t>(targetWidth - static_cast<uint32_t>(sx), static_cast<uint32_t>(layout.width)),
                              std::min<uint32_t>(targetHeight - static_cast<uint32_t>(sy), static_cast<uint32_t>(layout.height))};
        rhi_cmd_set_scissor(cl, &scissor);
        RhiBinding uniform{};
        uniform.slot = 0u;
        uniform.type = RHI_BIND_UNIFORM_BUFFER;
        uniform.buffer = h.nativeParams[slot];
        uniform.offset = block;
        uniform.size = sizeof values;
        RhiBinding bindings[2]{};
        bindings[0].slot = 1u;
        bindings[0].type = RHI_BIND_SAMPLED_TEXTURE;
        bindings[0].texture = s.texture;
        bindings[0].aspect = RHI_ASPECT_COLOR;
        bindings[1].slot = 1u;
        bindings[1].type = RHI_BIND_SAMPLER;
        bindings[1].sampler = mode == 0 && h.presentNearest && h.nearest.id ? h.nearest : h.sampler;
        const RhiBindGroupDesc group0{h.nativeLayouts[0], &uniform, 1u};
        const RhiBindGroupDesc group1{h.nativeLayouts[1], nullptr, 0u};
        const RhiBindGroupDesc group2{h.nativeLayouts[2], bindings, 2u};
        rhi_cmd_set_pipeline(cl, headset ? h.flatPipeline : h.nativePipeline);
        rhi_cmd_set_bind_group(cl, 0u, rhi_create_bind_group(&group0));
        rhi_cmd_set_bind_group(cl, 1u, rhi_create_bind_group(&group1));
        rhi_cmd_set_bind_group(cl, 2u, rhi_create_bind_group(&group2));
        rhi_cmd_draw(cl, 3u, 0u, 1u);
    }

    // (VR_DESIGN.md) The two eyes' pictures side by side, each in its half of the window at its own shape. With a headset the
    // window is only for those watching: the left eye's, its middle filling the window.
    void drawEyes(RhiCommandList cl, uint32_t targetWidth, uint32_t targetHeight, const Shown &s)
    {
        Host &h = g_host;
        const bool one = rc::xr::attached();
        const float half = static_cast<float>(targetWidth) * (one ? 1.0f : 0.5f), tall = static_cast<float>(targetHeight);
        const float kx = half / s.pictureWidth, ky = tall / s.pictureHeight, k = one ? std::max(kx, ky) : std::min(kx, ky);
        const float w = s.pictureWidth * k, ht = s.pictureHeight * k;
        for (int e = 0; e < (one ? 1 : 2); ++e)
        {
            const float x = half * static_cast<float>(e) + (half - w) * 0.5f, y = (tall - ht) * 0.5f;
            const RhiViewport viewport{x, y, w * s.texWidth / s.pictureWidth, ht * static_cast<float>(s.texHeight) / s.pictureHeight, 0.0f, 1.0f};
            const RhiRect scissor = one ? RhiRect{0, 0, targetWidth, targetHeight}
                                        : RhiRect{static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<uint32_t>(w), static_cast<uint32_t>(ht)};
            RhiBinding b[2]{};
            b[0].slot = 1u;
            b[0].type = RHI_BIND_SAMPLED_TEXTURE;
            b[0].texture = e ? s.right : s.texture;
            b[0].aspect = RHI_ASPECT_COLOR;
            b[1].slot = 1u;
            b[1].type = RHI_BIND_SAMPLER;
            b[1].sampler = h.sampler;
            const RhiBindGroupDesc group0{h.layouts[0], nullptr, 0u}, group1{h.layouts[1], nullptr, 0u}, group2{h.layouts[2], b, 2u};
            rhi_cmd_set_viewport(cl, &viewport);
            rhi_cmd_set_scissor(cl, &scissor);
            rhi_cmd_set_pipeline(cl, h.pipeline);
            rhi_cmd_set_bind_group(cl, 0u, rhi_create_bind_group(&group0));
            rhi_cmd_set_bind_group(cl, 1u, rhi_create_bind_group(&group1));
            rhi_cmd_set_bind_group(cl, 2u, rhi_create_bind_group(&group2));
            rhi_cmd_draw(cl, 3u, 0u, 1u);
        }
    }

    // Clears target (in RENDER_TARGET) to black and draws the picture letterboxed at its aspect: the raylib loop's
    // window. Used for the swapchain's image and for a screenshot of it.
    void drawPicture(RhiCommandList cl, RhiTexture target, uint32_t targetWidth, uint32_t targetHeight, const Shown &s, bool headset = false)
    {
        Host &h = g_host;
        RhiRenderPassDesc pass{};
        pass.color[0].texture = target;
        pass.color[0].load = RHI_LOAD_CLEAR;
        pass.color[0].clear[3] = 1.0f; // black, as the raylib window's ClearBackground(BLACK)
        pass.color[0].store = RHI_STORE_STORE;
        pass.colorCount = 1u;
        pass.width = targetWidth;
        pass.height = targetHeight;
        rhi_cmd_begin_render_pass(cl, &pass);
        if (s.texture.id && s.right.id)
            drawEyes(cl, targetWidth, targetHeight, s);
        else if (s.texture.id && s.native && h.nativePipeline.id)
            drawNative(cl, targetWidth, targetHeight, s, headset);
        else if (s.texture.id)
        {
            // The raylib loop's letterbox: the widest rectangle of the display's aspect, centred.
            const float screenWidth = static_cast<float>(targetWidth), screenHeight = static_cast<float>(targetHeight);
            const float shape = s.aspect > 0.0f ? s.aspect : 4.0f / 3.0f;
            float drawWidth = screenWidth, drawHeight = screenWidth / shape;
            if (drawHeight > screenHeight)
            {
                drawHeight = screenHeight;
                drawWidth = screenHeight * shape;
            }
            const float x0 = (screenWidth - drawWidth) * 0.5f, y0 = (screenHeight - drawHeight) * 0.5f;
            // The native target is 640 x 256 of which the picture is the top `height` rows: the viewport is stretched
            // down by texHeight / height and the scissor keeps the letterbox.
            const float stretch = s.native && s.height && s.texHeight > s.height ? static_cast<float>(s.texHeight) / s.height : 1.0f;
            const RhiViewport viewport{x0, y0, drawWidth, drawHeight * stretch, 0.0f, 1.0f};
            rhi_cmd_set_viewport(cl, &viewport);
            const int32_t sx = static_cast<int32_t>(x0), sy = static_cast<int32_t>(y0);
            const RhiRect scissor = s.native ? RhiRect{sx, sy, std::min<uint32_t>(targetWidth - static_cast<uint32_t>(sx), static_cast<uint32_t>(drawWidth + 0.5f)),
                                                       std::min<uint32_t>(targetHeight - static_cast<uint32_t>(sy), static_cast<uint32_t>(drawHeight + 0.5f))}
                                             : RhiRect{0, 0, targetWidth, targetHeight};
            rhi_cmd_set_scissor(cl, &scissor);
            RhiBinding bindings[2]{};
            bindings[0].slot = 1u;
            bindings[0].type = RHI_BIND_SAMPLED_TEXTURE;
            bindings[0].texture = s.texture;
            bindings[0].aspect = RHI_ASPECT_COLOR;
            bindings[1].slot = 1u;
            bindings[1].type = RHI_BIND_SAMPLER;
            bindings[1].sampler = s.native && h.presentNearest && h.nearest.id ? h.nearest : h.sampler;
            const RhiBindGroupDesc group0{h.layouts[0], nullptr, 0u};
            const RhiBindGroupDesc group1{h.layouts[1], nullptr, 0u};
            const RhiBindGroupDesc group2{h.layouts[2], bindings, 2u};
            rhi_cmd_set_pipeline(cl, h.pipeline);
            rhi_cmd_set_bind_group(cl, 0u, rhi_create_bind_group(&group0));
            rhi_cmd_set_bind_group(cl, 1u, rhi_create_bind_group(&group1));
            rhi_cmd_set_bind_group(cl, 2u, rhi_create_bind_group(&group2));
            rhi_cmd_draw(cl, 3u, 0u, 1u);
        }
        rhi_cmd_end_render_pass(cl);
    }

    // (VR_DESIGN.md) A new picture into the headset: the eyes', or the flat screen's. Without a new one it keeps the last.
    void showInHeadset(const Shown &s, uint64_t cycle)
    {
        Host &h = g_host;
        const bool eyes = s.right.id != 0u;
        if (!s.native || !s.texture.id || (cycle == h.headsetCycle && eyes == h.headsetEyes))
            return;
        h.headsetCycle = cycle;
        h.headsetEyes = eyes;
        RhiCommandList cl = rhi_begin_commands();
        if (eyes)
            rc::xr::showEyes(cl, s.texture, s.right, static_cast<uint32_t>(s.pictureWidth), static_cast<uint32_t>(s.pictureHeight));
        else
        {
            uint32_t w = 0u, ht = 0u;
            rc::xr::flatSize(w, ht);
            const RhiTextureBarrier toDraw{h.flat, h.flatDrawn ? RHI_STATE_SHADER_READ : RHI_STATE_UNDEFINED, RHI_STATE_RENDER_TARGET};
            rhi_cmd_barrier(cl, &toDraw, 1u);
            drawPicture(cl, h.flat, w, ht, s, true);
            const RhiTextureBarrier toRead{h.flat, RHI_STATE_RENDER_TARGET, RHI_STATE_SHADER_READ};
            rhi_cmd_barrier(cl, &toRead, 1u);
            h.flatDrawn = true;
            rc::xr::showFlat(cl, h.flat, w, ht);
        }
        rhi_submit(cl);
        rc::xr::released();
    }

    void presentPicture(const uint8_t *pixels, uint32_t width, uint32_t height, float aspect)
    {
        Host &h = g_host;
        if (!h.window)
            return;
        // A lost device cannot be drawn with again: the game ends and the launcher says why (RC_VK_TEST_LOST=<n>: as if at
        // the n-th picture).
        static const uint64_t testLost = [] { const char *v = std::getenv("RC_VK_TEST_LOST"); return v ? std::strtoull(v, nullptr, 10) : 0ull; }();
        static uint64_t calls = 0;
        if (rhi_device_lost() || (testLost && ++calls >= testLost))
        {
            static bool told = false;
            if (!told)
                std::fprintf(stderr, "[vk-host] the graphics device was lost: the game ends\n");
            told = true;
            ps2_host_display::fail(ps2_host_display::ExitGraphicsLost);
            return;
        }
        if (h.native && h.f7Presses && rc::gsoff::active())
        {
            // (R2) There is no emulated GS picture to show.
            h.f7Presses = 0;
            std::fprintf(stderr, "[vk-host] F7: the emulated GS is off; RC_VK_GS=on keeps it for this comparison\n");
        }
        if (h.native && h.f7Presses)
        {
            if (h.f7Presses & 1u)
                h.showNative = !h.showNative;
            h.f7Presses = 0;
            updateTitle();
            std::fprintf(stderr, "[vk-host] F7: showing the %s picture\n", h.showNative ? "native" : "emulated GS");
        }
        rhi_wait_frame();
        const uint32_t slot = rhi_frame_slot();
        // RC_VK_PICTURE=native: every list the EE thread published since the last frame is drawn, whichever picture is
        // shown (the targets and textures must follow the game).
        rc::live::HostView native{};
        rc::live::HostRequest request{};
        // (Vulkan as the default) The slow-GPU guard may draw below the Anti-aliasing setting (never above it).
        const int antiAliasing = h.guard.enabled() ? h.guard.antiAliasing(ps2_host_display::antiAliasing()) : ps2_host_display::antiAliasing();
        if (h.native)
        {
            // (Vulkan R4) The window's layout as the raylib loop publishes it: the render request the enhanced picture
            // follows (PS2X_GS_HW_TARGET asks for another size), with the Anti-aliasing and texture filter settings.
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(h.window, &pw, &ph);
            if (rc::xr::running()) // (VR_DESIGN.md) the flat screen's size
            {
                uint32_t fw = 0u, fh = 0u;
                rc::xr::flatSize(fw, fh);
                pw = static_cast<int>(fw);
                ph = static_cast<int>(fh);
            }
            if (pw > 0 && ph > 0)
                ps2_host_display::publishLayout(ps2_host_display::layoutPicture(static_cast<float>(pw), static_cast<float>(ph), 1.0f));
            ps2_host_display::renderRequest(request.width, request.height);
            if (h.guard.enabled() && h.guard.scale() < 1.0f && request.width && request.height)
            {
                request.width = std::max(1u, static_cast<uint32_t>(std::lround(request.width * h.guard.scale())));
                request.height = std::max(1u, static_cast<uint32_t>(std::lround(request.height * h.guard.scale())));
            }
            request.supersample = antiAliasing == ps2_host_display::AntiAliasing2x ? 1.41421f : antiAliasing == ps2_host_display::AntiAliasing4x ? 2.0f : 1.0f;
            request.overlayFilter = ps2_host_display::overlayFilter();
            request.worldFilter = ps2_host_display::worldFilter();
            rc::rd::Stereo stereo; // (VR_DESIGN.md)
            if (rc::vr::on() && rc::vr::inScene() && (rc::vr::pretend() || rc::xr::running()))
            {
                if (rc::vr::pretend())
                    rc::vr::eyeSize(request.width, request.height);
                else
                    rc::xr::eyeSize(request.width, request.height);
                request.supersample = 1.0f;
                stereo = rc::vr::pretend() ? rc::vr::views(0u, aspect) : rc::xr::views(aspect);
                request.stereo = &stereo;
            }
            RhiCommandList cl = rhi_begin_commands();
            ps2_host_display::notePictureTaken();
            native = rc::live::recordFrame(cl, rc::live::enhanced() ? &request : nullptr);
            rhi_submit(cl);
            if (h.guard.enabled() && !rc::vr::on()) // (an eye has the headset's size)
            {
                const int fps = ps2_host_display::targetFrameRate();
                const double wait = h.guard.sample(native.gpuFresh, native.gpuListsMs, native.gpuLists, native.gpuPresentMs,
                                                   fps > 0 ? 1000.0 / fps : 0.0,
                                                   static_cast<double>(native.texWidth) * static_cast<double>(native.texHeight));
                if (wait > 0.0) // RC_VK_GPU_GUARD_TEST_SLOW: the frame takes as long as on the slower GPU
                    std::this_thread::sleep_for(std::chrono::microseconds(static_cast<long long>(wait * 1000.0)));
            }
        }
        const bool showNative = h.native && h.showNative && native.valid && native.height;
        h.nativeShown = showNative;
        if (h.gpuReady && pixels && width && height && !showNative)
        {
            if (!h.picture.id || h.pictureWidth != width || h.pictureHeight != height)
            {
                std::fprintf(stderr, "[vk-host] emulated GS picture %ux%u\n", width, height);
                if (h.picture.id)
                    rhi_destroy_texture(h.picture);
                RhiTextureDesc desc{};
                desc.width = width;
                desc.height = height;
                desc.mipLevels = 1u;
                desc.format = RHI_FMT_RGBA8_UNORM;
                desc.usage = RHI_TEX_SAMPLED | RHI_TEX_COPY_DST;
                desc.debugName = "GS picture";
                h.picture = rhi_create_texture(&desc);
                h.pictureWidth = width;
                h.pictureHeight = height;
                h.pictureFilled = false;
            }
            const uint64_t bytes = static_cast<uint64_t>(width) * height * 4u;
            if (!h.upload[slot].id || h.uploadSize[slot] < bytes)
            {
                if (h.upload[slot].id)
                    rhi_destroy_buffer(h.upload[slot]);
                const RhiBufferDesc desc{bytes, RHI_BUF_COPY_SRC, RHI_MEM_UPLOAD, "GS picture upload"};
                h.upload[slot] = rhi_create_buffer(&desc);
                h.uploadSize[slot] = h.upload[slot].id ? bytes : 0u;
            }
            void *mapped = h.picture.id && h.upload[slot].id ? rhi_map_buffer(h.upload[slot]) : nullptr;
            if (mapped)
            {
                std::memcpy(mapped, pixels, bytes);
                rhi_unmap_buffer(h.upload[slot]);
                RhiCommandList cl = rhi_begin_commands();
                const RhiTextureBarrier toCopy{h.picture, h.pictureFilled ? RHI_STATE_SHADER_READ : RHI_STATE_UNDEFINED,
                                               RHI_STATE_COPY_DST};
                rhi_cmd_barrier(cl, &toCopy, 1u);
                rhi_cmd_copy_buffer_to_texture(cl, h.upload[slot], 0u, width * 4u, h.picture, 0u, RhiRect{0, 0, width, height});
                const RhiTextureBarrier toRead{h.picture, RHI_STATE_COPY_DST, RHI_STATE_SHADER_READ};
                rhi_cmd_barrier(cl, &toRead, 1u);
                rhi_submit(cl);
                h.pictureFilled = true;
                ++h.uploads;
            }
        }

        Shown shown;
        if (h.gpuReady && (showNative ? native.texture.id != 0u : h.picture.id != 0u && h.pictureFilled && width && height))
        {
            shown.texture = showNative ? native.texture : h.picture;
            shown.native = showNative;
            if (showNative)
            {
                shown.right = native.right;
                shown.texWidth = static_cast<float>(native.texWidth);
            }
            shown.height = native.height;
            shown.texHeight = native.texHeight;
            shown.pictureWidth = native.pictureWidth;
            shown.pictureHeight = native.pictureHeight;
            if (rc::live::enhanced())
            {
                shown.supersample = request.supersample;
                shown.fxaa = antiAliasing == ps2_host_display::AntiAliasingFxaa;
            }
        }
        shown.aspect = aspect;
        if (rc::xr::running())
            showInHeadset(shown, native.cycle);
        // Minimised: nothing to show, but the lists were taken. Left waiting they were merged again and again, which slowed
        // the game to a crawl and grew without end.
        if (windowMinimized())
            return;
        RhiTexture backbuffer = rhi_acquire_backbuffer();
        uint32_t targetWidth = 0u, targetHeight = 0u;
        if (!backbuffer.id || !rhi_swapchain_size(&targetWidth, &targetHeight) || !targetWidth || !targetHeight)
        {
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(h.window, &pw, &ph);
            if (pw > 0 && ph > 0)
                rhi_resize_swapchain(static_cast<uint32_t>(pw), static_cast<uint32_t>(ph), h.vsync);
            ++h.skipped;
            return;
        }
        RhiCommandList cl = rhi_begin_commands();
        const RhiTextureBarrier toTarget{backbuffer, RHI_STATE_UNDEFINED, RHI_STATE_RENDER_TARGET};
        rhi_cmd_barrier(cl, &toTarget, 1u);
        const bool stampPass = showNative && rhi_timestamps_supported(); // (Vulkan R4) the window's pass, for the presenter's report
        if (stampPass)
            rhi_cmd_write_timestamp(cl, rc::live::presentStamp());
        drawPicture(cl, backbuffer, targetWidth, targetHeight, shown);
        if (stampPass)
            rhi_cmd_write_timestamp(cl, rc::live::presentStamp() + 1u);
        // (Vulkan R1) A screenshot of the window: the same drawing into a texture of the swapchain's size and format,
        // read back after the present.
        RhiTexture captureTarget{};
        if (h.captureWanted)
        {
            h.captureWanted = false;
            RhiTextureDesc desc{};
            desc.width = targetWidth;
            desc.height = targetHeight;
            desc.mipLevels = 1u;
            desc.format = rhi_swapchain_format();
            desc.usage = RHI_TEX_RENDER_TARGET | RHI_TEX_COPY_SRC;
            desc.debugName = "window screenshot";
            captureTarget = rhi_create_texture(&desc);
            if (captureTarget.id)
            {
                const RhiTextureBarrier toDraw{captureTarget, RHI_STATE_UNDEFINED, RHI_STATE_RENDER_TARGET};
                rhi_cmd_barrier(cl, &toDraw, 1u);
                drawPicture(cl, captureTarget, targetWidth, targetHeight, shown);
                const RhiTextureBarrier toCopy{captureTarget, RHI_STATE_RENDER_TARGET, RHI_STATE_COPY_SRC};
                rhi_cmd_barrier(cl, &toCopy, 1u);
            }
        }
        const RhiTextureBarrier toPresent{backbuffer, RHI_STATE_RENDER_TARGET, RHI_STATE_PRESENT};
        rhi_cmd_barrier(cl, &toPresent, 1u);
        rhi_submit(cl);
        ps2x::crashinfo::test(ps2x::crashinfo::Place::Window); // RC_CRASH_TEST
        rhi_present();
        ++h.presents;
        h.nativeCycle = showNative ? native.cycle : 0u;
        if (captureTarget.id)
        {
            const size_t bytes = static_cast<size_t>(targetWidth) * targetHeight * 4u;
            h.capture.assign(bytes, 0u);
            uint32_t pitch = 0u;
            h.captureReady = rhi_readback_texture(captureTarget, RHI_ASPECT_COLOR, h.capture.data(), bytes, &pitch) &&
                             pitch == targetWidth * 4u;
            if (h.captureReady)
            {
                const bool bgra = rhi_swapchain_format() == RHI_FMT_BGRA8_UNORM;
                for (size_t i = 0; i < bytes; i += 4u)
                {
                    if (bgra)
                        std::swap(h.capture[i], h.capture[i + 2u]);
                    h.capture[i + 3u] = 0xFFu; // the window shows no alpha
                }
                h.captureWidth = static_cast<int>(targetWidth);
                h.captureHeight = static_cast<int>(targetHeight);
            }
            rhi_wait_idle();
            rhi_destroy_texture(captureTarget);
        }
        if (h.native)
            rc::live::afterPresent(pixels, width, height);
    }

    void present(const uint8_t *pixels, uint32_t width, uint32_t height, float aspect)
    {
        Host &h = g_host;
        rc::xr::beginFrame(); // (VR_DESIGN.md) waits for the headset, if there is one
        if (rc::xr::running() != h.headsetRunning)
        {
            h.headsetRunning = rc::xr::running();
            h.headsetCycle = 0u;
            setPresentMode(h.swapInterval, h.variableRefresh);
        }
        presentPicture(pixels, width, height, aspect);
        rc::xr::endFrame();
    }

    // The emulated GS picture is read back only while it can be shown: the GS picture is on, F7 was pressed, the native
    // picture is not ready, or a screenshot pair waits for it.
    bool wantsGsPicture()
    {
        const Host &h = g_host;
        if (rc::gsoff::active()) // (R2) the emulated GS draws nothing: no drain, latch or read-back at all
            return false;
        return !h.native || !h.showNative || h.f7Presses != 0u || !h.nativeShown || rc::live::shotPending();
    }

    bool keyDown(int key)
    {
        const SDL_Scancode code = scancodeFor(key);
        return code != SDL_SCANCODE_UNKNOWN && g_host.keys[code];
    }

    bool keyPressed(int key)
    {
        const SDL_Scancode code = scancodeFor(key);
        return code != SDL_SCANCODE_UNKNOWN && g_host.keys[code] && !g_host.previousKeys[code];
    }

    uint32_t mouseMask(int button)
    {
        switch (button)
        {
        case rl::MouseLeft: return SDL_BUTTON_LMASK;
        case rl::MouseRight: return SDL_BUTTON_RMASK;
        case rl::MouseMiddle: return SDL_BUTTON_MMASK;
        default: return 0u;
        }
    }

    bool mouseButtonDown(int button) { return (g_host.mouseButtons & mouseMask(button)) != 0u; }
    bool mouseButtonPressed(int button)
    {
        const uint32_t mask = mouseMask(button);
        return (g_host.mouseButtons & mask) != 0u && (g_host.previousMouseButtons & mask) == 0u;
    }

    void mouseDelta(float *x, float *y)
    {
        *x = g_host.mouseX;
        *y = g_host.mouseY;
    }

    void setMouseCaptured(bool captured)
    {
        if (g_host.window && captured != g_host.mouseCaptured)
            SDL_SetWindowRelativeMouseMode(g_host.window, captured);
        g_host.mouseCaptured = captured;
    }

    SDL_Gamepad *gamepadAt(int gamepad)
    {
        return gamepad >= 0 && gamepad < kMaxGamepads ? g_host.gamepads[gamepad] : nullptr;
    }

    bool gamepadAvailable(int gamepad) { return gamepadAt(gamepad) != nullptr; }

    // raylib's trigger as a button: the GLFW axis (-1..1) above 0.1.
    bool triggerDown(SDL_Gamepad *pad, SDL_GamepadAxis axis)
    {
        return SDL_GetGamepadAxis(pad, axis) / 32767.0f * 2.0f - 1.0f > 0.1f;
    }

    bool gamepadButtonDown(int gamepad, int button)
    {
        SDL_Gamepad *pad = gamepadAt(gamepad);
        if (!pad)
            return false;
        switch (button)
        {
        case rl::PadLeftFaceUp: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
        case rl::PadLeftFaceRight: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        case rl::PadLeftFaceDown: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        case rl::PadLeftFaceLeft: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        case rl::PadRightFaceUp: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH);
        case rl::PadRightFaceRight: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST);
        case rl::PadRightFaceDown: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH);
        case rl::PadRightFaceLeft: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST);
        case rl::PadLeftTrigger1: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        case rl::PadLeftTrigger2: return triggerDown(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        case rl::PadRightTrigger1: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        case rl::PadRightTrigger2: return triggerDown(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
        case rl::PadMiddleLeft: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
        case rl::PadMiddle: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_GUIDE);
        case rl::PadMiddleRight: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START);
        case rl::PadLeftThumb: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_STICK);
        case rl::PadRightThumb: return SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
        default: return false;
        }
    }

    float gamepadAxis(int gamepad, int axis)
    {
        SDL_Gamepad *pad = gamepadAt(gamepad);
        const bool trigger = axis == rl::AxisLeftTrigger || axis == rl::AxisRightTrigger;
        if (!pad)
            return trigger ? -1.0f : 0.0f; // raylib's answer for a missing pad
        static constexpr SDL_GamepadAxis kAxes[6] = {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX,
                                                     SDL_GAMEPAD_AXIS_RIGHTY, SDL_GAMEPAD_AXIS_LEFT_TRIGGER,
                                                     SDL_GAMEPAD_AXIS_RIGHT_TRIGGER};
        if (axis < 0 || axis >= 6)
            return 0.0f;
        const float value = static_cast<float>(SDL_GetGamepadAxis(pad, kAxes[axis]));
        // GLFW's ranges, which raylib passes on: sticks -1..1, triggers -1 (released) to 1 (SDL: 0..32767).
        return trigger ? value / 32767.0f * 2.0f - 1.0f : std::clamp(value / 32767.0f, -1.0f, 1.0f);
    }

    const ps2_host_platform::Hooks kHooks{
        open,
        close,
        pumpEvents,
        minimized,
        focused,
        windowSize,
        setScreenMode,
        present,
        keyDown,
        keyPressed,
        mouseButtonDown,
        mouseButtonPressed,
        mouseDelta,
        setMouseCaptured,
        gamepadAvailable,
        gamepadButtonDown,
        gamepadAxis,
        wantsGsPicture,
        setPresentMode,
        presentModeName,
        monitorRefreshHz,
        fullscreen,
        pictureSequence,
        requestCapture,
        takeCapture,
        ownClock,
    };

    // Installed before main, so before the runtime is made, and after the settings (read by a constructor of priority 101,
    // which sets ps2_host_platform::g_rendererSetting). (Vulkan as the default, 2026-12-10) RC_RENDERER=gs|vk, else
    // settings.ini's renderer=opengl|vulkan, else Vulkan. OpenGL: the raylib window as before.
    const bool kInstalled = []
    {
        const char *renderer = std::getenv("RC_RENDERER");
        bool named = renderer && *renderer;
        if (named && std::string_view(renderer) != "gs" && std::string_view(renderer) != "vk")
        {
            std::fprintf(stderr, "[vk-host] RC_RENDERER=%s is not gs or vk; ignored\n", renderer);
            named = false;
        }
        const int setting = ps2_host_platform::g_rendererSetting;
        const bool vulkan = named ? std::string_view(renderer) == "vk" : setting != 1;
        const char *source = named ? (vulkan ? "RC_RENDERER=vk" : "RC_RENDERER=gs")
                             : setting == 1 ? "settings.ini renderer=opengl"
                             : setting == 0 ? "settings.ini renderer=vulkan"
                                            : "the default; settings.ini has no renderer= line";
        if (!vulkan)
        {
            std::fprintf(stderr, "[vk-host] renderer: OpenGL, the emulated GS (%s)\n", source);
            return false;
        }
        g_host.fullDefault = !named;
        ps2_host_platform::install(&kHooks);
        std::fprintf(stderr, "[vk-host] renderer: Vulkan (%s): SDL3 window and input, RHI presentation, raylib audio only\n", source);
        // RC_VK_PICTURE=native (the default unless RC_RENDERER=vk): the live 2D renderer's reader joins the capture's
        // consumers now, before the runtime exists. (R2) With it the emulated GS gets a backend that draws nothing, unless
        // RC_VK_GS=on (gs_off.h).
        if (rc::live::installFromEnvironment(g_host.fullDefault))
            rc::gsoff::installFromEnvironment();
        return true;
    }();
}
