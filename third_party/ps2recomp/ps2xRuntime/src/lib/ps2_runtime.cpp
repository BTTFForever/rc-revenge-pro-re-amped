#include "runtime/gs/gs_survey.h"
#include "runtime/ps2_async_vif.h"
#include "runtime/ps2_hitch_log.h"
#include "ps2_runtime.h"
#include "runtime/ps2_save_state.h"
#include "runtime/ps2_display_options.h"
#include "runtime/ps2_perf_overlay.h"
#include "runtime/ps2_io_trace.h"
#include "ps2_log.h"
#include "ps2_stubs.h"
#include "ps2_syscalls.h"
#include "game_overrides.h"
#include "ps2_runtime_macros.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/gs/gs_shared_present.h"
#include "runtime/ee_scheduler.h"
#include "ThreadPriority.h"
#include "ThreadNaming.h"
#include "GuestKernelMemory.h"
#include "Kernel/Stubs/Audio.h"
#include "Kernel/Stubs/GS.h"
#include "Kernel/Stubs/MPEG.h"
#include "ps2_host_backend.h"
#include "ps2_iop_host.h"
#include "ps2_host_input.h"
#include "ps2_host_gamepad.h"
#include "ps2_host_platform.h"
#include "ps2_capture_hooks.h"
#include "ps2x/iop/iop_subsystem.h"
#if defined(PS2X_DXGI_PRESENT)
#include "ps2_dxgi_present.h"
#endif

#include <string_view>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <array>
#include <cstring>
#include <limits>
#include <chrono>
#include <atomic>
#include <thread>
#include <unordered_map>
#include <utility>
#include <sstream>
#include <rlgl.h>

// PS2X_WATCH_RECT (the watch below) reads a few of the window's pixels each present.
#if defined(_WIN32)
extern "C" __declspec(dllimport) void __stdcall glReadPixels(int x, int y, int width, int height, unsigned format, unsigned type, void *pixels);
#define PS2X_HAS_WATCH_RECT 1
#endif

namespace ps2_stubs
{
    void resetSifState();
}

namespace ps2_host_display
{
    std::atomic<float> displayAspect{4.0f / 3.0f};
    std::atomic<float> windowAspect{4.0f / 3.0f};
    std::atomic<bool> fitWindow{false};
    std::atomic<bool> keepFourThree{false};
    std::atomic<float> fourThreeBars{0.0f};
    bool startMaximized = false;
    bool headless = false;

    void setAspect(float aspect)
    {
        displayAspect.store(aspect, std::memory_order_relaxed);
    }

    void setKeepFourThree(bool enabled, float bars)
    {
        fourThreeBars.store(enabled ? bars : 0.0f, std::memory_order_relaxed);
        keepFourThree.store(enabled, std::memory_order_relaxed);
    }

    float aspect()
    {
        if (keepFourThree.load(std::memory_order_relaxed))
            return 4.0f / 3.0f;
        if (fitWindow.load(std::memory_order_relaxed))
            return windowAspect.load(std::memory_order_relaxed);
        const float set = displayAspect.load(std::memory_order_relaxed);
        return set > 0.0f ? set : autoAspect();
    }

    float autoAspect()
    {
        return std::clamp(windowAspect.load(std::memory_order_relaxed), kAutoAspectMin, kAutoAspectMax);
    }

    void setFitWindow(bool enabled)
    {
        fitWindow.store(enabled, std::memory_order_relaxed);
    }

    std::atomic<float> overscanCrop{0.0f};
    void setOverscanCrop(float fraction)
    {
        overscanCrop.store(fraction, std::memory_order_relaxed);
    }

    void updateWindowAspect()
    {
        int width = 0;
        int height = 0;
        if (const ps2_host_platform::Hooks *platform = ps2_host_platform::hooks())
            platform->windowSize(&width, &height);
        else
        {
            width = GetScreenWidth();
            height = GetScreenHeight();
        }
        if (width > 0 && height > 0)
            windowAspect.store(static_cast<float>(width) / static_cast<float>(height), std::memory_order_relaxed);
    }

    void setStartMaximized(bool enabled)
    {
        startMaximized = enabled;
    }

    void setHeadless(bool enabled)
    {
        headless = enabled;
    }

    int initialWidth = 0, initialHeight = 0;
    std::atomic<int> screenMode{ScreenWindow};
    std::atomic<bool> screenRequested{false};
    std::atomic<int> targetFpsRequest{0};

    void setInitialWindowSize(int width, int height)
    {
        initialWidth = width;
        initialHeight = height;
    }

    void requestScreenMode(int mode)
    {
        screenMode.store(std::clamp(mode, 0, static_cast<int>(ScreenExclusive)), std::memory_order_relaxed);
        screenRequested.store(true, std::memory_order_release);
    }

    int takeScreenMode(bool isFullscreen, bool toggle)
    {
        using Clock = std::chrono::steady_clock;
        static bool waiting = false;
        static Clock::time_point due;
        const int mode = screenMode.load(std::memory_order_relaxed);
        if (toggle)
        {
            waiting = false;
            return isFullscreen ? ScreenWindow : std::max<int>(mode, ScreenBorderless);
        }
        if (screenRequested.exchange(false, std::memory_order_acq_rel))
        {
            waiting = true;
            due = Clock::now() + std::chrono::milliseconds(mode == ScreenExclusive ? 1000 : 0);
        }
        if (!waiting || Clock::now() < due)
            return -1;
        waiting = false;
        return mode;
    }

    void requestTargetFps(int fps)
    {
        targetFpsRequest.store(fps, std::memory_order_release);
    }

    // RC (Quit Game on the main menu, 2026-12-10): the window loops stop as for the window's close button.
    std::atomic<bool> quitRequest{false};

    static std::atomic<int> g_exitStatus{ExitOk};
    void fail(ExitStatus status)
    {
        int none = ExitOk;
        g_exitStatus.compare_exchange_strong(none, status, std::memory_order_acq_rel);
        requestQuit();
    }
    int exitStatus() { return g_exitStatus.load(std::memory_order_acquire); }

    void requestQuit()
    {
        quitRequest.store(true, std::memory_order_release);
    }

    bool quitRequested()
    {
        return quitRequest.load(std::memory_order_acquire);
    }

    std::atomic<int> swapIntervalRequest{0x7fff}; // 0x7fff: none
    std::atomic<bool> variableRefresh{false};
    int hostTargetFps = 60; // the window loop's frame cap without variable refresh (PS2X_REFRESH_HZ, race frame rate)
    std::atomic<int> monitorHz{0};
    std::chrono::steady_clock::time_point pictureTakenAt{}; // notePictureTaken, until the window loop has used it
    void notePictureTaken() { pictureTakenAt = std::chrono::steady_clock::now(); }

    void requestSwapInterval(int interval)
    {
        swapIntervalRequest.store(interval, std::memory_order_release);
    }

    void setVariableRefresh(bool enabled)
    {
        variableRefresh.store(enabled, std::memory_order_release);
    }

    int monitorRefreshHz()
    {
        return monitorHz.load(std::memory_order_acquire);
    }

    // RC (Vulkan as the default: the slow-GPU guard's budget) the window loop's frame cap as it is now.
    int targetFrameRate()
    {
        return hostTargetFps;
    }

    // RC: window-based render resolution and anti-aliasing (ps2_display_options.h).
    std::atomic<int> antiAliasingMode{AntiAliasingOff};
    std::atomic<uint64_t> windowPixels{0u}; // publishLayout's window: width in the low half, height in the high
    std::atomic<uint64_t> renderSize{0u}; // bit 63: set; width in bits 0-19, height in bits 20-39

    void setAntiAliasing(int mode)
    {
        antiAliasingMode.store(std::clamp(mode, 0, static_cast<int>(AntiAliasingCount) - 1), std::memory_order_relaxed);
    }

    int antiAliasing()
    {
        return antiAliasingMode.load(std::memory_order_relaxed);
    }

    std::atomic<int> renderLineCount{0};

    void setRenderLines(int lines)
    {
        renderLineCount.store(lines, std::memory_order_relaxed);
    }

    int renderLines()
    {
        return renderLineCount.load(std::memory_order_relaxed);
    }

    bool resolutionWindowSize(int workWidth, int workHeight, int &width, int &height)
    {
        const int lines = renderLines();
        if (lines == 0)
            return false;
        const float shape = displayAspect.load(std::memory_order_relaxed);
        const float h = static_cast<float>(lines < 0 ? 480 : lines); // the PS2's: 640 x 480, wider with a wider aspect
        const float w = std::round(h * (shape > 0.0f ? shape : lines < 0 ? 4.0f / 3.0f : 16.0f / 9.0f));
        const float k = std::min({1.0f, static_cast<float>(std::max(workWidth, 320)) / w, static_cast<float>(std::max(workHeight, 240)) / h});
        width = static_cast<int>(std::lround(w * k));
        height = static_cast<int>(std::lround(h * k));
        return true;
    }

    bool pickMonitorMode(const ScreenSize *modes, int count, ScreenSize desktop, ScreenSize &mode)
    {
        const int lines = renderLines();
        if (lines == 0)
        {
            mode = desktop;
            return true;
        }
        const float shape = static_cast<float>(desktop.width) / static_cast<float>(std::max(desktop.height, 1));
        float best = 1e9f;
        for (int i = 0; i < count; ++i)
        {
            // The PS2's picture: 640 x 480 in Europe too, as monitors have no 512 lines.
            if (lines < 0 ? modes[i].width != 640 || modes[i].height != 480 : modes[i].height != lines)
                continue;
            const float off = std::fabs(static_cast<float>(modes[i].width) / static_cast<float>(modes[i].height) - shape);
            // Another shape would have bars or be stretched, as the monitor scales it: the picture is scaled instead.
            if (off < best && (lines < 0 || off < shape * 0.03f))
            {
                best = off;
                mode = modes[i];
            }
        }
        return best < 1e9f;
    }

    // RC: texture filtering (ps2_display_options.h).
    std::atomic<int> overlayFilterMode{OverlayFilterOriginal}, worldFilterMode{WorldFilterOriginal};

    void setTextureFilters(int overlay, int world)
    {
        overlayFilterMode.store(std::clamp(overlay, 0, static_cast<int>(OverlayFilterCount) - 1), std::memory_order_relaxed);
        worldFilterMode.store(std::clamp(world, 0, static_cast<int>(WorldFilterCount) - 1), std::memory_order_relaxed);
    }

    int overlayFilter()
    {
        return overlayFilterMode.load(std::memory_order_relaxed);
    }

    int worldFilter()
    {
        return worldFilterMode.load(std::memory_order_relaxed);
    }

    bool renderRequest(uint32_t &width, uint32_t &height)
    {
        static const uint64_t forced = []
        {
            unsigned w = 0u, h = 0u;
            const char *v = std::getenv("PS2X_GS_HW_TARGET");
            return v && std::sscanf(v, "%ux%u", &w, &h) == 2 && w > 0u && h > 0u && w < (1u << 20) && h < (1u << 20)
                       ? (1ull << 63) | w | (static_cast<uint64_t>(h) << 20)
                       : 0ull;
        }();
        const uint64_t v = forced ? forced : renderSize.load(std::memory_order_acquire);
        if (!(v >> 63))
            return false;
        width = static_cast<uint32_t>(v & 0xFFFFFu);
        height = static_cast<uint32_t>((v >> 20) & 0xFFFFFu);
        const int lines = forced ? 0 : renderLines();
        const uint64_t window = windowPixels.load(std::memory_order_acquire);
        if (lines < 0 && static_cast<uint32_t>(window) != 640u) // a window or monitor of 640 across is that size already
        {
            width = 640u;
            height = static_cast<uint32_t>(-lines);
        }
        else if (const uint32_t windowLines = static_cast<uint32_t>(window >> 32); lines > 0 && windowLines != 0u && windowLines != static_cast<uint32_t>(lines))
        {
            const double k = static_cast<double>(lines) / windowLines;
            width = std::max(1u, static_cast<uint32_t>(std::lround(width * k)));
            height = std::max(1u, static_cast<uint32_t>(std::lround(height * k)));
        }
        return true;
    }

    // Where the picture goes in a window of screenWidth x screenHeight (its units; pixelsPerUnit window pixels each):
    // the aspect setting's rectangle (the whole window with fit-to-window), in whole units and centred, and the
    // composed picture's size that shows it one to one: the rectangle in pixels plus the overscan crop on each side.
    // (PictureLayout: ps2_display_options.h.)
    float overscanCropFraction()
    {
        return overscanCrop.load(std::memory_order_relaxed);
    }

    float overscanCropFractionY()
    {
        const float bars = fourThreeBars.load(std::memory_order_relaxed);
        return bars + overscanCropFraction() * (1.0f - 2.0f * bars);
    }

    void publishLayout(const PictureLayout &layout)
    {
        windowPixels.store(static_cast<uint32_t>(layout.screenWidth) | static_cast<uint64_t>(static_cast<uint32_t>(layout.screenHeight)) << 32,
                           std::memory_order_release);
        renderSize.store((1ull << 63) | static_cast<uint64_t>(std::clamp(layout.fullWidth, 0, 0xFFFFF)) |
                             (static_cast<uint64_t>(std::clamp(layout.fullHeight, 0, 0xFFFFF)) << 20),
                         std::memory_order_release);
    }

    PictureLayout layoutPicture(float screenWidth, float screenHeight, float pixelsPerUnit)
    {
        PictureLayout layout;
        float width = screenWidth, height = screenHeight;
        if (!fitWindow.load(std::memory_order_relaxed) || keepFourThree.load(std::memory_order_relaxed))
        {
            float displayAspect = aspect();
            if (!keepFourThree.load(std::memory_order_relaxed) && ps2_host_display::displayAspect.load(std::memory_order_relaxed) <= 0.0f)
                displayAspect = std::clamp(screenWidth / screenHeight, kAutoAspectMin, kAutoAspectMax); // this window's own size
            height = screenWidth / displayAspect;
            if (height > screenHeight)
            {
                height = screenHeight;
                width = screenHeight * displayAspect;
            }
        }
        layout.width = std::max(1.0f, std::round(width));
        layout.height = std::max(1.0f, std::round(height));
        layout.x = std::floor((screenWidth - layout.width) * 0.5f);
        layout.y = std::floor((screenHeight - layout.height) * 0.5f);
        layout.showWidth = std::max(1, static_cast<int>(std::lround(layout.width * pixelsPerUnit)));
        layout.showHeight = std::max(1, static_cast<int>(std::lround(layout.height * pixelsPerUnit)));
        const float crop = std::clamp(overscanCrop.load(std::memory_order_relaxed), 0.0f, 0.25f);
        // rounded up: at least the fraction asked for, so no row or column of the unpainted border shows
        layout.cropX = static_cast<int>(std::ceil(layout.showWidth * crop / (1.0f - 2.0f * crop) - 0.001f));
        const float cropY = std::clamp(overscanCropFractionY(), 0.0f, 0.25f);
        layout.cropY = static_cast<int>(std::ceil(layout.showHeight * cropY / (1.0f - 2.0f * cropY) - 0.001f));
        layout.screenWidth = static_cast<int>(std::lround(screenWidth * pixelsPerUnit));
        layout.screenHeight = static_cast<int>(std::lround(screenHeight * pixelsPerUnit));
        layout.fullWidth = layout.showWidth + 2 * layout.cropX;
        layout.fullHeight = layout.showHeight + 2 * layout.cropY;
        return layout;
    }

    // The raylib window's layout now, published for the renderer.
    PictureLayout publishWindowLayout()
    {
        const float screenWidth = static_cast<float>(std::max(1, GetScreenWidth()));
        const float screenHeight = static_cast<float>(std::max(1, GetScreenHeight()));
        const float pixelsPerUnit = std::max(1, GetRenderWidth()) / screenWidth;
        const PictureLayout layout = layoutPicture(screenWidth, screenHeight, pixelsPerUnit);
        publishLayout(layout);
        return layout;
    }
}

#if !defined(PLATFORM_VITA)
extern "C" void glfwSwapInterval(int interval);       // raylib's GLFW (desktop)
extern "C" int glfwExtensionSupported(const char *extension);
#if defined(__linux__)
// GLX directly (the window's context is current on the window thread, but the shared-present code makes it current
// with GLX itself, so GLFW's own idea of the current context can't be relied on here).
extern "C" void *glXGetCurrentDisplay();
extern "C" unsigned long glXGetCurrentDrawable();
extern "C" const char *glXQueryExtensionsString(void *display, int screen);
extern "C" void (*glXGetProcAddressARB(const unsigned char *name))();
#endif

struct GLFWmonitor;
struct GLFWvidmode { int width, height, redBits, greenBits, blueBits, refreshRate; };
extern "C" GLFWmonitor **glfwGetMonitors(int *count);
extern "C" const GLFWvidmode *glfwGetVideoModes(GLFWmonitor *monitor, int *count);

// The raylib window from one ps2_host_display::ScreenMode to another, at the resolution asked for (renderLines); the mode it
// is in then. Borderless is an undecorated window over the monitor; exclusive is GLFW's fullscreen, which sets the monitor's
// mode, gives it back while the game is minimised (it is when it loses the focus) and at the end.
static int setRaylibScreenMode(int current, int want, bool &restoreMaximized)
{
    namespace D = ps2_host_display;
    static int windowWidth = 0, windowHeight = 0; // the window's size before a fullscreen mode
    const int monitor = GetCurrentMonitor();
    D::ScreenSize mode{};
    if (want == D::ScreenExclusive)
    {
        int monitors = 0, count = 0;
        GLFWmonitor **list = glfwGetMonitors(&monitors);
        const GLFWvidmode *found = monitor < monitors ? glfwGetVideoModes(list[monitor], &count) : nullptr;
        std::vector<D::ScreenSize> sizes;
        for (int i = 0; found && i < count; ++i)
            sizes.push_back({found[i].width, found[i].height});
        static D::ScreenSize desktop{};
        if (current != D::ScreenExclusive)
            desktop = {GetMonitorWidth(monitor), GetMonitorHeight(monitor)};
        if (!D::pickMonitorMode(sizes.data(), static_cast<int>(sizes.size()), desktop, mode))
        {
            std::fprintf(stderr, "[screen] the monitor has no mode of %d lines in its own shape: borderless, the picture scaled\n", std::abs(D::renderLines()));
            want = D::ScreenBorderless;
        }
    }
    if (want == D::ScreenBorderless && current == want)
        return current;
    ps2_host_input::releaseMouse();
    if (current == D::ScreenBorderless)
        ToggleBorderlessWindowed();
    else if (current == D::ScreenExclusive)
    {
        ToggleFullscreen();
        SetWindowSize(windowWidth, windowHeight);
    }
    else if (want != D::ScreenWindow)
    {
        // A fullscreen window is sized by its mode; a maximised one would stay framed.
        restoreMaximized = IsWindowMaximized();
        if (restoreMaximized)
            RestoreWindow();
        windowWidth = GetScreenWidth();
        windowHeight = GetScreenHeight();
    }
    if (want == D::ScreenBorderless)
        ToggleBorderlessWindowed();
    else if (want == D::ScreenExclusive)
    {
        SetWindowSize(mode.width, mode.height);
        ToggleFullscreen();
        std::fprintf(stderr, "[screen] exclusive fullscreen: the monitor at %dx%d\n", mode.width, mode.height);
    }
    else if (int w = 0, h = 0; D::resolutionWindowSize(GetMonitorWidth(monitor) - 16, GetMonitorHeight(monitor) - 88, w, h))
    {
        if (IsWindowMaximized())
            RestoreWindow();
        const Vector2 at = GetMonitorPosition(monitor);
        SetWindowSize(w, h);
        SetWindowPosition(static_cast<int>(at.x) + (GetMonitorWidth(monitor) - w) / 2, static_cast<int>(at.y) + std::max(32, (GetMonitorHeight(monitor) - 48 - h) / 2));
    }
    else if (restoreMaximized && current != D::ScreenWindow)
        MaximizeWindow();
    return want;
}

// Sets the window's swap interval; returns the interval applied (-1 falls back to 1 without late-swap tearing).
static int applySwapInterval(int interval)
{
#if defined(__linux__)
    if (std::getenv("PS2X_VSYNC_DEBUG"))
        std::fprintf(stderr, "[present] glx current display %p drawable %lu\n", glXGetCurrentDisplay(), glXGetCurrentDrawable());
    if (void *display = glXGetCurrentDisplay(); display && glXGetCurrentDrawable() != 0ul)
    {
        const char *extensions = glXQueryExtensionsString(display, 0);
        const auto has = [&](const char *name)
        {
            if (!extensions)
                return false;
            const size_t n = std::strlen(name);
            for (const char *p = std::strstr(extensions, name); p; p = std::strstr(p + n, name))
                if (p[n] == ' ' || p[n] == '\0')
                    return true;
            return false;
        };
        if (std::getenv("PS2X_VSYNC_DEBUG"))
            std::fprintf(stderr, "[present] glx display %p drawable %lu extensions %s\n", display, glXGetCurrentDrawable(), extensions ? extensions : "-");
        using SwapIntervalEXT = void (*)(void *, unsigned long, int);
        const auto swap = reinterpret_cast<SwapIntervalEXT>(glXGetProcAddressARB(reinterpret_cast<const unsigned char *>("glXSwapIntervalEXT")));
        if (swap && has("GLX_EXT_swap_control"))
        {
            if (interval < 0 && !has("GLX_EXT_swap_control_tear"))
                interval = 1;
            swap(display, glXGetCurrentDrawable(), interval);
            return interval;
        }
    }
#endif
    if (interval < 0 && !glfwExtensionSupported("GLX_EXT_swap_control_tear") && !glfwExtensionSupported("WGL_EXT_swap_control_tear"))
        interval = 1;
    glfwSwapInterval(interval);
    return interval;
}
#endif

#define ELF_MAGIC 0x464C457F // "\x7FELF" in little endian
#define ET_EXEC 2            // Executable file
#define EM_MIPS 8            // MIPS architecture
#define PT_LOAD 1            // Loadable segment

#if defined(PLATFORM_VITA)
static constexpr int HOST_WINDOW_WIDTH = 960;
static constexpr int HOST_WINDOW_HEIGHT = 544;
#else
static constexpr int HOST_WINDOW_WIDTH = 640;
static constexpr int HOST_WINDOW_HEIGHT = 480;
#endif
struct ElfHeader
{
    uint32_t magic;
    uint8_t elf_class;
    uint8_t endianness;
    uint8_t version;
    uint8_t os_abi;
    uint8_t abi_version;
    uint8_t padding[7];
    uint16_t type;
    uint16_t machine;
    uint32_t version2;
    uint32_t entry;
    uint32_t phoff;
    uint32_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
};

struct ProgramHeader
{
    uint32_t type;
    uint32_t offset;
    uint32_t vaddr;
    uint32_t paddr;
    uint32_t filesz;
    uint32_t memsz;
    uint32_t flags;
    uint32_t align;
};

namespace
{
    constexpr uint32_t kGuestHeapDefaultBase = 0x00100000u;
    constexpr uint32_t kGuestHeapDefaultAlignment = 16u;
    constexpr uint32_t kGuestHeapSafetyPad = 0x1000u;
    constexpr uint32_t kGuestHeapHardLimit = 0x01F00000u;

    constexpr uint32_t COP0_CAUSE_EXCCODE_MASK = 0x0000007Cu;
    constexpr uint32_t COP0_CAUSE_BD = 0x80000000u;
    constexpr uint32_t COP0_STATUS_EXL = 0x00000002u;
    constexpr uint32_t COP0_STATUS_BEV = 0x00400000u;
    constexpr uint32_t EXCEPTION_VECTOR_GENERAL = 0x80000080u;
    constexpr uint32_t EXCEPTION_VECTOR_TLB_REFILL = 0x80000000u;
    constexpr uint32_t EXCEPTION_VECTOR_BOOT = 0xBFC00200u;

    struct DispatchHistory
    {
        std::array<uint32_t, 64> pcs{};
        uint32_t next = 0u;
        bool wrapped = false;
    };

    thread_local DispatchHistory g_dispatchHistory;
    thread_local uint64_t g_guestJumpSerial = 0u;

    struct BranchEvent
    {
        uint32_t kind;
        uint32_t source;
        uint32_t target;
        uint32_t sp;
        uint32_t ra;
        uint32_t extra;
    };

    struct BranchTrace
    {
        std::vector<BranchEvent> events;
        size_t next = 0u;
        bool wrapped = false;
    };

    const size_t g_branchTraceSize = []() -> size_t
    {
        const char *value = std::getenv("PS2X_BRANCH_TRACE");
        return value ? static_cast<size_t>(std::strtoul(value, nullptr, 10)) : 0u;
    }();

    const bool g_dispatchHistoryEnabled = []() -> bool
    {
        const char *value = std::getenv("PS2X_DISPATCH_HISTORY");
        return g_branchTraceSize != 0u || (value && *value && std::string_view(value) != "0");
    }();

    const bool g_singleLookup = []() -> bool
    {
        const char *setting = std::getenv("PS2X_EE_SINGLE_LOOKUP");
        return !setting || std::string_view(setting) != "0";
    }();

    BranchTrace *branchTraceSlow()
    {
        const size_t size = g_branchTraceSize;
        if (size == 0u)
        {
            return nullptr;
        }
        thread_local BranchTrace trace;
        if (trace.events.empty())
        {
            trace.events.resize(size);
        }
        return &trace;
    }

    inline BranchTrace *branchTrace()
    {
        if (g_branchTraceSize == 0u)
        {
            return nullptr;
        }
        return branchTraceSlow();
    }

    inline void pushBranchEvent(uint32_t kind, uint32_t source, uint32_t target, R5900Context *ctx, uint32_t extra)
    {
        if (g_branchTraceSize == 0u)
        {
            return;
        }
        BranchTrace *trace = branchTraceSlow();
        if (!trace)
        {
            return;
        }
        trace->events[trace->next] = {kind, source, target, static_cast<uint32_t>(_mm_extract_epi32(ctx->r[29], 0)),
                                      static_cast<uint32_t>(_mm_extract_epi32(ctx->r[31], 0)), extra};
        trace->next = (trace->next + 1u) % trace->events.size();
        if (trace->next == 0u)
        {
            trace->wrapped = true;
        }
    }

    void dumpBranchTrace()
    {
        BranchTrace *trace = branchTrace();
        if (!trace)
        {
            return;
        }
        const char *path = std::getenv("PS2X_BRANCH_TRACE_FILE");
        FILE *file = path ? std::fopen(path, "w") : nullptr;
        FILE *out = file ? file : stderr;
        const size_t count = trace->wrapped ? trace->events.size() : trace->next;
        static const char *const kKinds[] = {"call", "ret", "jump", "sched"};
        for (size_t i = 0; i < count; ++i)
        {
            const BranchEvent &e = trace->events[(trace->next + trace->events.size() - count + i) % trace->events.size()];
            std::fprintf(out, "%s src=%08x dst=%08x sp=%08x ra=%08x x=%08x\n", kKinds[e.kind & 3u], e.source, e.target, e.sp, e.ra, e.extra);
        }
        if (file)
        {
            std::fclose(file);
        }
    }

    bool computeFileCrc32(const std::string &path, uint32_t &crcOut)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }

        static const std::array<uint32_t, 256> table = []
        {
            std::array<uint32_t, 256> values{};
            for (uint32_t i = 0; i < values.size(); ++i)
            {
                uint32_t value = i;
                for (uint32_t bit = 0; bit < 8; ++bit)
                {
                    value = (value & 1u) ? (0xEDB88320u ^ (value >> 1u)) : (value >> 1u);
                }
                values[i] = value;
            }
            return values;
        }();

        uint32_t crc = 0xFFFFFFFFu;
        std::array<uint8_t, 16 * 1024> buffer{};
        while (file.good())
        {
            file.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize count = file.gcount();
            for (std::streamsize i = 0; i < count; ++i)
            {
                crc = table[(crc ^ buffer[static_cast<size_t>(i)]) & 0xFFu] ^ (crc >> 8u);
            }
        }
        if (file.bad())
        {
            return false;
        }
        crcOut = ~crc;
        return true;
    }

    inline void pushDispatchPc(uint32_t pc)
    {
        if (!g_dispatchHistoryEnabled)
        {
            return;
        }
        DispatchHistory &h = g_dispatchHistory;
        h.pcs[h.next] = pc;
        h.next = (h.next + 1u) % static_cast<uint32_t>(h.pcs.size());
        if (h.next == 0u)
        {
            h.wrapped = true;
        }
    }

    std::string formatDispatchHistory()
    {
        const DispatchHistory &h = g_dispatchHistory;
        const uint32_t count = h.wrapped ? static_cast<uint32_t>(h.pcs.size()) : h.next;
        if (count == 0u)
        {
            return "(empty)";
        }

        std::ostringstream oss;
        bool first = true;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t idx = (h.next + h.pcs.size() - count + i) % static_cast<uint32_t>(h.pcs.size());
            if (!first)
            {
                oss << " -> ";
            }
            first = false;
            oss << "0x" << std::hex << h.pcs[idx];
        }
        return oss.str();
    }

    uint32_t selectExceptionVector(const R5900Context *ctx, bool tlbRefill)
    {
        if (ctx->cop0_status & COP0_STATUS_BEV)
        {
            return EXCEPTION_VECTOR_BOOT;
        }
        return tlbRefill ? EXCEPTION_VECTOR_TLB_REFILL : EXCEPTION_VECTOR_GENERAL;
    }

    void seedVu0IdleSuccess(R5900Context *ctx)
    {
        if (!ctx)
        {
            return;
        }

        ctx->vu0_clip_flags = 0;
        ctx->vu0_clip_flags2 = 0;
        ctx->vu0_mac_flags = 0;
        ctx->vu0_status = 0;
        ctx->vu0_q = 1.0f;
        ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(0x3F800000));
        ctx->vu0_vpu_stat = 0;
        ctx->vu0_vpu_stat2 = 0;
    }

    void copyVu0ContextToState(const R5900Context *ctx, VU1State &state)
    {
        std::memset(&state, 0, sizeof(state));

        for (uint32_t i = 0; i < 32u; ++i)
        {
            _mm_storeu_ps(state.vf[i], ctx->vu0_vf[i]);
        }
        for (uint32_t i = 0; i < 16u; ++i)
        {
            state.vi[i] = static_cast<int16_t>(ctx->vi[i]);
        }

        _mm_storeu_ps(state.acc, ctx->vu0_acc);
        state.q = ctx->vu0_q;
        state.p = ctx->vu0_p;
        state.i = ctx->vu0_i;
        alignas(16) uint32_t rWords[4]{};
        _mm_storeu_si128(reinterpret_cast<__m128i *>(rWords), _mm_castps_si128(ctx->vu0_r));
        state.r = 0x3F800000u | (rWords[0] & 0x007FFFFFu);
        state.pc = ctx->vu0_pc;
        state.mac = ctx->vu0_mac_flags;
        state.clip = ctx->vu0_clip_flags;
        state.status = ctx->vu0_status;
        state.itop = ctx->vu0_itop;
        state.dBitEnabled = (ctx->vu0_fbrst & (1u << 2)) != 0u;
        state.tBitEnabled = (ctx->vu0_fbrst & (1u << 3)) != 0u;

        state.vf[0][0] = 0.0f;
        state.vf[0][1] = 0.0f;
        state.vf[0][2] = 0.0f;
        state.vf[0][3] = 1.0f;
        state.vi[0] = 0;
    }

    void copyVu0StateToContext(const VU1State &state, R5900Context *ctx)
    {
        for (uint32_t i = 0; i < 32u; ++i)
        {
            ctx->vu0_vf[i] = _mm_loadu_ps(state.vf[i]);
        }
        for (uint32_t i = 0; i < 16u; ++i)
        {
            ctx->vi[i] = static_cast<uint16_t>(state.vi[i]);
        }

        ctx->vu0_acc = _mm_loadu_ps(state.acc);
        ctx->vu0_q = state.q;
        ctx->vu0_p = state.p;
        ctx->vu0_i = state.i;
        ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(state.r)));
        ctx->vu0_mac_flags = state.mac;
        ctx->vu0_clip_flags = state.clip;
        ctx->vu0_clip_flags2 = state.clip;
        ctx->vu0_status = static_cast<uint16_t>(state.status);
        ctx->vu0_itop = state.itop;
        ctx->vu0_pc = state.pc;
        ctx->vu0_tpc = state.pc;
        ctx->vu0_vpu_stat = (ctx->vu0_vpu_stat & 0xFF00u) | (state.stoppedByD ? (1u << 1) : 0u) | (state.stoppedByT ? (1u << 2) : 0u);
        ctx->vu0_vpu_stat2 = 0;

        ctx->vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
        ctx->vi[0] = 0;
    }

    void raiseCop0Exception(R5900Context *ctx, uint32_t exceptionCode, bool tlbRefill = false)
    {
        if (ctx->in_delay_slot)
        {
            ctx->cop0_epc = ctx->branch_pc;
            ctx->cop0_cause = (ctx->cop0_cause & ~COP0_CAUSE_EXCCODE_MASK) |
                              ((exceptionCode << 2) & COP0_CAUSE_EXCCODE_MASK) |
                              COP0_CAUSE_BD;
        }
        else
        {
            ctx->cop0_epc = ctx->pc;
            ctx->cop0_cause = (ctx->cop0_cause & ~(COP0_CAUSE_EXCCODE_MASK | COP0_CAUSE_BD)) |
                              ((exceptionCode << 2) & COP0_CAUSE_EXCCODE_MASK);
        }

        ctx->cop0_status |= COP0_STATUS_EXL;
        ctx->pc = selectExceptionVector(ctx, tlbRefill);
        ctx->in_delay_slot = false;
    }

    std::filesystem::path normalizeAbsolutePath(const std::filesystem::path &path)
    {
        if (path.empty())
        {
            return {};
        }

#if defined(PLATFORM_VITA)
        const std::string generic = path.generic_string();
        const std::size_t colon = generic.find(':');
        if (colon != std::string::npos && colon != 0u)
        {
            const std::size_t slash = generic.find_first_of("/\\");
            if (slash == std::string::npos || colon < slash)
            {
                return path.lexically_normal();
            }
        }
#endif

        std::error_code ec;
        const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
        if (ec)
        {
            return path.lexically_normal();
        }
        return absolute.lexically_normal();
    }

    PS2Runtime::IoPaths &runtimeIoPaths()
    {
        static PS2Runtime::IoPaths paths = []()
        {
            PS2Runtime::IoPaths defaults;
            std::error_code ec;
            const std::filesystem::path cwd = std::filesystem::current_path(ec);
            defaults.elfDirectory = ec ? std::filesystem::path(".") : cwd.lexically_normal();
            defaults.hostRoot = defaults.elfDirectory;
            defaults.cdRoot = defaults.elfDirectory;
            defaults.mcRoot = defaults.elfDirectory / "mc0";
            return defaults;
        }();

        return paths;
    }

    std::string readGuestPrintableString(const uint8_t *rdram, uint32_t addr, size_t maxLen)
    {
        std::string out;
        if (!rdram || maxLen == 0)
        {
            return out;
        }

        out.reserve(std::min<size_t>(maxLen, 64));
        for (size_t i = 0; i < maxLen; ++i)
        {
            const char ch = static_cast<char>(rdram[(addr + static_cast<uint32_t>(i)) & PS2_RAM_MASK]);
            if (ch == '\0')
            {
                break;
            }
            if (ch >= 0x20 && ch < 0x7F)
            {
                out.push_back(ch);
            }
            else
            {
                out.push_back('.');
            }
        }
        return out;
    }
}

// tex null (RC: a host platform presents, ps2_host_platform.h): no raylib texture; *pixels then points at the
// latest picture (RGBA8, outWidth x outHeight) and *fresh says whether it was copied in this call.
namespace ps2x::vu1run
{
    namespace
    {
        std::atomic<uint64_t> g_runs{0}, g_largest{0}, g_overUpstream{0}, g_guardStops{0};
    }

    void accountRun(uint64_t cycles)
    {
        g_runs.fetch_add(1u, std::memory_order_relaxed);
        uint64_t largest = g_largest.load(std::memory_order_relaxed);
        while (cycles > largest && !g_largest.compare_exchange_weak(largest, cycles, std::memory_order_relaxed))
        {
        }
        if (cycles > kUpstreamRunCycles && g_overUpstream.fetch_add(1u, std::memory_order_relaxed) == 0u)
            std::cerr << "[vu1] a run took " << cycles << " cycles (upstream's limit of " << kUpstreamRunCycles
                      << " would have cut it; the guard is " << kRunGuardCycles << ")" << std::endl;
        if (cycles >= kRunGuardCycles && g_guardStops.fetch_add(1u, std::memory_order_relaxed) < 8u)
            std::cerr << "[vu1] run stopped by the guard after " << cycles << " cycles (a runaway program?)" << std::endl;
    }

    RunStats runStats()
    {
        return {g_runs.load(), g_largest.load(), g_overUpstream.load(), g_guardStops.load()};
    }
}

static void UploadFrame(Texture2D *tex, PS2Runtime *rt, uint32_t &outWidth, uint32_t &outHeight,
                        bool hashImages, GSSharedPresent::Frame &diagnostic,
                        const std::vector<uint8_t> **pixels = nullptr, bool *fresh = nullptr, bool wantPicture = true)
{
    static uint64_t s_lastPresentationTick = std::numeric_limits<uint64_t>::max();
    static uint32_t s_lastWidth = 0u;
    static uint32_t s_lastHeight = 0u;
    static std::vector<uint8_t> s_scratch;
    static uint64_t s_lastHash = 0u;
    if (pixels)
        *pixels = &s_scratch;
    if (fresh)
        *fresh = false;
    diagnostic.contentHash = s_lastHash;
    diagnostic.hashValid = hashImages && s_lastWidth != 0u && s_lastHeight != 0u;

    const uint64_t currentTick = rt->eeScheduler().currentVSyncTick();
    if (currentTick == s_lastPresentationTick)
    {
        outWidth = s_lastWidth;
        outHeight = s_lastHeight;
        return;
    }
    s_lastPresentationTick = currentTick;
    if (!wantPicture)
    {
        // The host shows another picture (RC_VK_PICTURE=native): no drain, latch or read-back. The next wanted picture
        // reads back synchronously (the GS backend drops read-backs older than 100 ms), so it is never an old one.
        diagnostic.hashValid = false;
        outWidth = s_lastWidth = 0u;
        outHeight = s_lastHeight = 0u;
        return;
    }
    // With VU1 on its own thread the display registers can run ahead of the drawing,
    // which shows a cleared buffer as a black frame. Let queued work finish first.
    // PS2X_PRESENT_DRAIN=0 (experiment): no drain here.
    static const bool drain = [] { const char *v = std::getenv("PS2X_PRESENT_DRAIN"); return !(v && *v == '0'); }();
    if (drain)
        ps2x::asyncvif::sync(rt->memory());
    rt->gs().latchHostPresentationFrame();
    if (GSSharedPresent::Active())
    {
        outWidth = outHeight = 0u;
        return;
    }

    uint32_t width = 0u;
    uint32_t height = 0u;
    if (!rt->gs().copyLatchedHostPresentationFrame(s_scratch, width, height) || width == 0u || height == 0u)
    {
        diagnostic.hashValid = false;
        outWidth = s_lastWidth = 0u;
        outHeight = s_lastHeight = 0u;
        return;
    }

    if (fresh)
        *fresh = true;
    if (tex && (tex->id == 0 || static_cast<uint32_t>(tex->width) != width || static_cast<uint32_t>(tex->height) != height))
    {
        if (tex->id != 0)
            UnloadTexture(*tex);
        Image image = GenImageColor(static_cast<int>(width), static_cast<int>(height), BLACK);
        *tex = LoadTextureFromImage(image);
        UnloadImage(image);
        SetTextureFilter(*tex, TEXTURE_FILTER_BILINEAR);
    }
    if (tex)
        UpdateTexture(*tex, s_scratch.data());
    if (hashImages)
    {
        const auto mix = [](uint32_t value)
        {
            value ^= value >> 16u;
            value *= 0x7feb352du;
            value ^= value >> 15u;
            value *= 0x846ca68bu;
            return value ^ (value >> 16u);
        };
        uint32_t sum = 0u;
        uint32_t hashXor = 0u;
        for (uint32_t i = 0u; i < width * height; ++i)
        {
            uint32_t pixel;
            std::memcpy(&pixel, s_scratch.data() + static_cast<size_t>(i) * 4u, sizeof(pixel));
            const uint32_t value = mix(pixel ^ mix(i + 1u));
            sum += value;
            hashXor ^= mix(value ^ 0x9e3779b9u);
        }
        diagnostic.contentHash = s_lastHash = static_cast<uint64_t>(sum) | (static_cast<uint64_t>(hashXor) << 32u);
        diagnostic.width = width;
        diagnostic.height = height;
        diagnostic.hashValid = true;
    }
    outWidth = s_lastWidth = width;
    outHeight = s_lastHeight = height;
}

PS2Runtime::PS2Runtime()
{
    m_iopHost = std::make_unique<PS2IopHostAdapter>(*this);
    m_iopSubsystem = std::make_unique<ps2x::iop::IopSubsystem>(*m_iopHost);
    m_iopHostMode = m_iopSubsystem->hostMode(); // RC: true from the start when built without the IOP emulator

    m_eeScheduler = std::make_unique<EeScheduler>(*this);

    // Assign rather than memset: R5900Context's constructor zeroes itself and
    // then applies the COP0 reset values, which a memset here would discard.
    m_cpuContext = R5900Context{};

    // R0 is always zero in MIPS
    m_cpuContext.r[0] = _mm_set1_epi32(0);
    m_cpuContext.vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
    m_cpuContext.vu0_q = 1.0f;
    m_cpuContext.vu0_r = _mm_castsi128_ps(_mm_set1_epi32(0x3F800000));

    // Stack pointer (SP) and global pointer (GP) will be set by the loaded ELF

    m_loadedModules.clear();
    m_guestHeapBlocks.clear();
    m_guestHeapBase = kGuestHeapDefaultBase;
    m_guestHeapEnd = kGuestHeapDefaultBase;
    m_guestHeapLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    m_guestHeapSuggestedBase = kGuestHeapDefaultBase;
    m_guestHeapConfigured = false;
    m_asyncCallbackStackFloor = ps2x::kernel_memory::kCallbackStackFloor;
    m_asyncCallbackStackTop = ps2x::kernel_memory::kCallbackStackTop;
}

void PS2Runtime::setDebugUiCallbacks(DebugUiCallback initCallback,
                                     DebugUiCallback drawCallback,
                                     DebugUiCallback shutdownCallback,
                                     void *userData)
{
    if (m_debugUiInitialized && m_debugUiShutdownCallback)
    {
        m_debugUiShutdownCallback(*this, m_debugUiUserData);
        m_debugUiInitialized = false;
    }

    m_debugUiInitCallback = initCallback;
    m_debugUiDrawCallback = drawCallback;
    m_debugUiShutdownCallback = shutdownCallback;
    m_debugUiUserData = userData;
}

PS2Runtime::~PS2Runtime()
{
    try
    {
        requestStop();
        m_iopSubsystem.reset();
        m_iopHost.reset();
#if defined(PLATFORM_VITA)
        m_audioBackend.stopAll();
        m_audioBackend.setAudioReady(false);
#else
        if (IsAudioDeviceReady())
        {
            m_audioBackend.stopAll();
            m_audioBackend.setAudioReady(false);
            CloseAudioDevice();
        }
#endif
        if (m_debugUiInitialized && m_debugUiShutdownCallback)
        {
            m_debugUiShutdownCallback(*this, m_debugUiUserData);
            m_debugUiInitialized = false;
        }

        if (IsWindowReady())
        {
            CloseWindow();
        }

        m_loadedModules.clear();
    }
    catch (const std::exception &e)
    {
        std::cerr << "[~PS2Runtime] cleanup exception: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "[~PS2Runtime] cleanup exception: unknown" << std::endl;
    }
}

ps2x::iop::ModuleLoadResult PS2Runtime::loadIopModule(std::string_view path, const void *arguments, uint32_t argumentSize)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->loadModule(path, arguments, argumentSize);
}

void PS2Runtime::setIopHostModules(std::vector<std::string> keys)
{
    m_iopSubsystem->setHostModules(std::move(keys));
}

ps2x::iop::ModuleLoadResult PS2Runtime::loadIopModuleBuffer(uint32_t guestAddress, const void *arguments, uint32_t argumentSize)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->loadModuleBuffer(guestAddress, arguments, argumentSize);
}

bool PS2Runtime::stopIopModule(int32_t moduleId, int32_t *result)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->stopModule(moduleId, result);
}

ps2x::iop::RpcAbi PS2Runtime::selectIopRpcAbi(const ps2x::iop::RpcAbiRequest &request) const
{
    return m_iopSubsystem->selectRpcAbi(request);
}

bool PS2Runtime::canBindIopRpc(uint32_t sid) const noexcept
{
    return m_iopSubsystem->canBindRpc(sid);
}

ps2x::iop::RpcResult PS2Runtime::handleIopRpc(uint8_t *rdram, R5900Context *ctx, ps2x::iop::RpcRequest request)
{
    auto scope = m_iopHost->enterCall(ctx, rdram);
    request.callToken = scope.token();
    return m_iopSubsystem->handleRpc(request);
}

void PS2Runtime::notifyIopSifTransfer(uint8_t *rdram, const ps2x::iop::SifTransfer &transfer)
{
    auto scope = m_iopHost->enterCall(nullptr, rdram);
    m_iopSubsystem->onSifTransfer(transfer);
}

void PS2Runtime::advanceIopEeCycles(uint64_t eeCycles) noexcept
{
    if (m_iopHostMode)
        return; // RC: host IOP mode (batch I1): no emulator to run
    m_iopSubsystem->runEeCycles(eeCycles);
}

void PS2Runtime::setIopHostMode(bool host)
{
    m_iopSubsystem->setHostMode(host);
    m_iopHostMode = m_iopSubsystem->hostMode(); // RC: stays host when built without the IOP emulator
}

bool PS2Runtime::reportUnknownIopRpcSid(uint32_t sid, std::string_view call)
{
    return m_iopSubsystem && m_iopSubsystem->reportUnknownRpcSid(sid, call);
}

void PS2Runtime::resetIop()
{
    m_iopSubsystem->reset();
}

ps2x::iop::DebugSnapshot PS2Runtime::iopDebugSnapshot() const
{
    return m_iopSubsystem->debugSnapshot();
}

uint32_t PS2Runtime::allocateIopMemory(uint32_t size, uint32_t alignment)
{
    return m_iopSubsystem ? m_iopSubsystem->allocateMemory(size, alignment) : 0u;
}

bool PS2Runtime::freeIopMemory(uint32_t address)
{
    return m_iopSubsystem && m_iopSubsystem->freeMemory(address);
}

bool PS2Runtime::readIopMemory(uint32_t address, void *destination, size_t size) const
{
    return m_iopSubsystem && m_iopSubsystem->readMemory(address, destination, size);
}

bool PS2Runtime::writeIopMemory(uint32_t address, const void *source, size_t size)
{
    return m_iopSubsystem && m_iopSubsystem->writeMemory(address, source, size);
}

bool PS2Runtime::zeroIopMemory(uint32_t address, size_t size)
{
    return m_iopSubsystem && m_iopSubsystem->zeroMemory(address, size);
}

bool PS2Runtime::isIopMemoryRange(uint32_t address, size_t size) const
{
    return m_iopSubsystem && m_iopSubsystem->isMemoryRange(address, size);
}

bool PS2Runtime::syncCoreSubsystems()
{
    uint8_t *const rdram = m_memory.getRDRAM();
    uint8_t *const gsVram = m_memory.getGSVRAM();
    if (!rdram || !gsVram)
    {
        return false;
    }

    if (m_boundRdram == rdram && m_boundGSVram == gsVram)
    {
        return true;
    }

    m_gs.init(gsVram, static_cast<uint32_t>(PS2_GS_VRAM_SIZE), &m_memory.gs());
    ps2x::asyncvif::setGifProcessor([this](const uint8_t *data, uint32_t size)
                                     { m_gs.processGIFPacket(data, size); });
    m_gifArbiter.setProcessPacketFn([this](const uint8_t *data, uint32_t size)
                                    {
                                        if (!ps2x::asyncvif::submitGif(data, size))
                                            m_gs.processGIFPacket(data, size); });
    m_memory.setGifArbiter(&m_gifArbiter);
    ps2x::asyncvif::setFbrstProvider([this]() -> uint32_t
                                     {
                                         R5900Context *context = m_eeScheduler ? m_eeScheduler->currentContext() : nullptr;
                                         return (context ? context : &m_cpuContext)->vu0_fbrst; });
    m_memory.setVu1MscalCallback([this](uint32_t startPC, uint32_t top, uint32_t itop)
                                 {
                                     const bool onVuThread = ps2x::asyncvif::onWorker();
                                     R5900Context *cpuContext = nullptr;
                                     if (!onVuThread)
                                     {
                                         cpuContext = m_eeScheduler ? m_eeScheduler->currentContext() : nullptr;
                                         if (!cpuContext)
                                             cpuContext = &m_cpuContext;
                                     }
                                     if (ps2_host_platform::g_vu1ProgramsOff.load(std::memory_order_relaxed))
                                     {
                                         // RC (Vulkan R2): the program is not run; VPU_STAT as after a run that ended at its E bit.
                                         if (cpuContext)
                                             cpuContext->vu0_vpu_stat &= ~0x0600u;
                                         return;
                                     }
                                     const uint32_t fbrst = onVuThread ? ps2x::asyncvif::currentFbrst() : cpuContext->vu0_fbrst;
                                     m_vu1.state().dBitEnabled = (fbrst & (1u << 10)) != 0u;
                                     m_vu1.state().tBitEnabled = (fbrst & (1u << 11)) != 0u;
                                     m_vu1.execute(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                   m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                   m_gs, &m_memory, startPC, top, itop, ps2x::vu1run::kRunGuardCycles);
                                     ps2x::vu1run::accountRun(m_vu1.lastRunCycles());
                                     if (cpuContext)
                                         cpuContext->vu0_vpu_stat =
                                             (cpuContext->vu0_vpu_stat & ~0x0600u) |
                                             (m_vu1.state().stoppedByD ? 0x0200u : 0u) |
                                             (m_vu1.state().stoppedByT ? 0x0400u : 0u); });
    ps2x::asyncvif::setVu1Timing({[this]() -> uint64_t
                                  { return m_eeScheduler ? m_eeScheduler->currentCycle() : 0u; },
                                  [this]() -> uint64_t
                                  { return m_vu1.state().cycles; },
                                  [this](uint64_t cycles) -> uint64_t
                                  { return m_eeScheduler ? m_eeScheduler->consumeCycles(cycles) : 0u; }});
    m_memory.setVu1MscntCallback([this](uint32_t top, uint32_t itop)
                                 {
                                     const bool onVuThread = ps2x::asyncvif::onWorker();
                                     R5900Context *cpuContext = nullptr;
                                     if (!onVuThread)
                                     {
                                         cpuContext = m_eeScheduler ? m_eeScheduler->currentContext() : nullptr;
                                         if (!cpuContext)
                                             cpuContext = &m_cpuContext;
                                     }
                                     if (ps2_host_platform::g_vu1ProgramsOff.load(std::memory_order_relaxed))
                                     {
                                         // RC (Vulkan R2): the program is not run; VPU_STAT as after a run that ended at its E bit.
                                         if (cpuContext)
                                             cpuContext->vu0_vpu_stat &= ~0x0600u;
                                         return;
                                     }
                                     const uint32_t fbrst = onVuThread ? ps2x::asyncvif::currentFbrst() : cpuContext->vu0_fbrst;
                                     m_vu1.state().dBitEnabled = (fbrst & (1u << 10)) != 0u;
                                     m_vu1.state().tBitEnabled = (fbrst & (1u << 11)) != 0u;
                                     m_vu1.resume(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                  m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                  m_gs, &m_memory, top, itop, ps2x::vu1run::kRunGuardCycles);
                                     ps2x::vu1run::accountRun(m_vu1.lastRunCycles());
                                     if (cpuContext)
                                         cpuContext->vu0_vpu_stat =
                                             (cpuContext->vu0_vpu_stat & ~0x0600u) |
                                             (m_vu1.state().stoppedByD ? 0x0200u : 0u) |
                                             (m_vu1.state().stoppedByT ? 0x0400u : 0u); });
    resetIop();
    m_vu0.reset();
    m_vu1.reset();

    m_boundRdram = rdram;
    m_boundGSVram = gsVram;
    return true;
}

bool PS2Runtime::initialize(const char *title)
{
    try
    {
        if (!m_memory.initialize())
        {
            std::cerr << "Failed to initialize PS2 memory" << std::endl;
            return false;
        }

#if defined(PLATFORM_VITA)
        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title); // raylib vita does not support audio
#else
        // RC: with a host platform (ps2_host_platform.h) it makes the window and raylib opens none; raylib's audio
        // device still plays without one (RENDERER_SURVEY.md).
        const ps2_host_platform::Hooks *platform = ps2_host_platform::hooks();
        if (platform)
        {
            // RC (Vulkan R1): the window's first size as the raylib window's, and PS2X_FULLSCREEN (or the settings file)
            // fullscreen, applied by the host loop.
            ps2_host_platform::g_initialWidth = ps2_host_display::initialWidth > 0 ? ps2_host_display::initialWidth : HOST_WINDOW_WIDTH;
            ps2_host_platform::g_initialHeight = ps2_host_display::initialHeight > 0 ? ps2_host_display::initialHeight : HOST_WINDOW_HEIGHT;
            if (const char *v = std::getenv("PS2X_FULLSCREEN"); v && (*v == '1' || *v == '2') && !ps2_host_display::headless)
                ps2_host_display::requestScreenMode(*v - '0');
            if (!platform->open(title))
            {
                // RC (Vulkan as the default): a host that withdrew its hooks (install(nullptr)) falls back to the
                // raylib window below; one that did not cannot run.
                if (ps2_host_platform::hooks())
                {
                    std::cerr << "Failed to open the host platform's window" << std::endl;
                    return false;
                }
                platform = nullptr;
            }
        }
        if (!platform)
        {
            SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_ALWAYS_RUN);
            if (ps2_host_display::headless)
                SetConfigFlags(FLAG_WINDOW_HIDDEN);
            InitWindow(ps2_host_display::initialWidth > 0 ? ps2_host_display::initialWidth : HOST_WINDOW_WIDTH,
                       ps2_host_display::initialHeight > 0 ? ps2_host_display::initialHeight : HOST_WINDOW_HEIGHT, title);
            if (!IsWindowReady()) // RC: no OpenGL context
            {
                std::cerr << "Failed to open an OpenGL window" << std::endl;
                ps2_host_display::fail(ps2_host_display::ExitNoGraphics);
                return false;
            }
            if (ps2_host_display::startMaximized && !ps2_host_display::headless)
                MaximizeWindow();
            SetExitKey(KEY_NULL);
            // PS2X_FULLSCREEN=1 or 2 (or the settings file): borderless or exclusive fullscreen.
            if (const char *v = std::getenv("PS2X_FULLSCREEN"); v && (*v == '1' || *v == '2') && !ps2_host_display::headless)
                ps2_host_display::requestScreenMode(*v - '0');
        }
        if (ps2_host_display::headless || PS2AudioBackend::hostOutput()) // RC: the native sound path's own output
        {
            m_audioBackend.setAudioReady(false);
        }
        else
        {
            InitAudioDevice();
            m_audioBackend.setAudioReady(IsAudioDeviceReady());
        }
        if (!platform)
            GSSharedPresent::CaptureHostContext();
#endif
        const bool coreReady = syncCoreSubsystems();
        GSSharedPresent::RestoreHostContext();
#if defined(PS2X_DXGI_PRESENT)
        // RC: the window's picture through a DXGI flip-model swap chain (independent flip and variable refresh in
        // borderless fullscreen without the driver's present-method setting); OpenGL's SwapBuffers when unavailable.
        if (!platform && !ps2_host_display::headless)
            ps2_dxgi_present::initialize();
#endif
        if (!coreReady)
        {
            std::cerr << "Failed to bind runtime core subsystems" << std::endl;
            return false;
        }
        // PS2X_REFRESH_HZ=<n>: the window presents up to n frames a second (with the vblank rate, Syscalls/System.cpp)
        {
            const char *refresh = std::getenv("PS2X_REFRESH_HZ");
            const int hz = refresh ? std::atoi(refresh) : 0;
            ps2_host_display::hostTargetFps = hz >= 30 && hz <= 500 ? hz : 60;
            SetTargetFPS(ps2_host_display::hostTargetFps);
        }
        // RC: the frame record (ps2_capture_hooks.h) observes this runtime from here on.
        if (const ps2x::capture::Hooks *capture = ps2x::capture::g_hooks; capture && capture->attach)
            capture->attach(this);
        // RC: the debug panel draws through raylib (rlImGui), so it is off with a host platform.
        if (m_debugUiInitCallback && !ps2_host_platform::hooks())
        {
            m_debugUiInitCallback(*this, m_debugUiUserData);
            m_debugUiInitialized = true;
        }

        return true;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Failed to initialize PS2 runtime: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "Failed to initialize PS2 runtime: unknown exception" << std::endl;
    }

    return false;
}

bool PS2Runtime::loadELF(const std::string &elfPath)
{
    configureIoPathsFromElf(elfPath);

    std::vector<uint8_t> bytes;
    {
        std::ifstream disk(elfPath, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(disk), std::istreambuf_iterator<char>());
    }
    if (!bytes.empty())
        if (const auto transform = ps2_game_overrides::elfTransform()) // RC: another release's executable, in this program's layout
            if (const std::string problem = transform(bytes); !problem.empty())
            {
                std::cerr << problem << std::endl;
                return false;
            }
    std::istringstream file(std::string(bytes.begin(), bytes.end()), std::ios::binary);
    if (bytes.empty())
    {
        std::cerr << "Failed to open ELF file: " << elfPath << std::endl;
        return false;
    }

    file.seekg(0, std::ios::end);
    const std::streamoff fileSize = file.tellg();
    if (fileSize < static_cast<std::streamoff>(sizeof(ElfHeader)))
    {
        std::cerr << "ELF file is too small: " << elfPath << std::endl;
        return false;
    }
    file.seekg(0, std::ios::beg);

    ElfHeader header{};
    if (!file.read(reinterpret_cast<char *>(&header), sizeof(header)))
    {
        std::cerr << "Failed to read ELF header from: " << elfPath << std::endl;
        return false;
    }

    if (header.magic != ELF_MAGIC)
    {
        std::cerr << "Invalid ELF magic number" << std::endl;
        return false;
    }

    if (header.elf_class != 1u || header.endianness != 1u)
    {
        std::cerr << "Unsupported ELF format (expected 32-bit little-endian)." << std::endl;
        return false;
    }

    if (header.machine != EM_MIPS || header.type != ET_EXEC)
    {
        std::cerr << "Not a MIPS executable ELF file" << std::endl;
        return false;
    }

    if (header.phnum != 0u && header.phentsize < sizeof(ProgramHeader))
    {
        std::cerr << "Unsupported ELF program-header entry size: " << header.phentsize << std::endl;
        return false;
    }

    const uint64_t programHeaderTableEnd =
        static_cast<uint64_t>(header.phoff) +
        static_cast<uint64_t>(header.phnum) * static_cast<uint64_t>(header.phentsize);
    if (programHeaderTableEnd > static_cast<uint64_t>(fileSize))
    {
        std::cerr << "ELF program-header table is out of range." << std::endl;
        return false;
    }

    m_cpuContext.pc = header.entry;
    m_debugPc.store(m_cpuContext.pc, std::memory_order_relaxed);

    uint32_t maxLoadedRdramEnd = kGuestHeapDefaultBase;
    uint32_t moduleBase = std::numeric_limits<uint32_t>::max();
    uint32_t moduleEnd = 0u;
    bool loadedAnySegment = false;

    for (uint16_t i = 0; i < header.phnum; i++)
    {
        const uint64_t phOffset =
            static_cast<uint64_t>(header.phoff) +
            static_cast<uint64_t>(i) * static_cast<uint64_t>(header.phentsize);
        if (phOffset + sizeof(ProgramHeader) > static_cast<uint64_t>(fileSize))
        {
            std::cerr << "ELF program header " << i << " is out of range." << std::endl;
            return false;
        }

        ProgramHeader ph{};
        file.seekg(static_cast<std::streamoff>(phOffset), std::ios::beg);
        if (!file.read(reinterpret_cast<char *>(&ph), sizeof(ph)))
        {
            std::cerr << "Failed to read ELF program header " << i << std::endl;
            return false;
        }

        if (ph.type != PT_LOAD || ph.memsz == 0u)
        {
            continue;
        }

        if (ph.filesz > ph.memsz)
        {
            std::cerr << "ELF segment " << i << " has filesz > memsz." << std::endl;
            return false;
        }

        const uint64_t segmentFileEnd = static_cast<uint64_t>(ph.offset) + static_cast<uint64_t>(ph.filesz);
        if (segmentFileEnd > static_cast<uint64_t>(fileSize))
        {
            std::cerr << "ELF segment " << i << " exceeds file bounds." << std::endl;
            return false;
        }

        const bool scratch =
            ph.vaddr >= PS2_SCRATCHPAD_BASE &&
            ph.vaddr < (PS2_SCRATCHPAD_BASE + PS2_SCRATCHPAD_SIZE);

        uint32_t physAddr = 0u;
        try
        {
            physAddr = m_memory.translateAddress(ph.vaddr);
        }
        catch (const std::exception &e)
        {
            std::cerr << "Failed to translate ELF segment " << i
                      << " virtual address 0x" << std::hex << ph.vaddr
                      << std::dec << ": " << e.what() << std::endl;
            return false;
        }
        const uint64_t regionSize = scratch ? static_cast<uint64_t>(PS2_SCRATCHPAD_SIZE)
                                            : static_cast<uint64_t>(PS2_RAM_SIZE);
        const uint64_t segmentMemEnd = static_cast<uint64_t>(physAddr) + static_cast<uint64_t>(ph.memsz);
        if (segmentMemEnd > regionSize)
        {
            std::cerr << "ELF segment " << i << " exceeds "
                      << (scratch ? "scratchpad" : "RDRAM")
                      << " bounds (vaddr=0x" << std::hex << ph.vaddr
                      << " memsz=0x" << ph.memsz << std::dec << ")." << std::endl;
            return false;
        }

        uint8_t *destBase = scratch ? m_memory.getScratchpad() : m_memory.getRDRAM();
        if (!destBase)
        {
            std::cerr << "ELF segment " << i << " has no destination memory backing." << std::endl;
            return false;
        }

        uint8_t *dest = destBase + physAddr;
        if (ph.filesz > 0u)
        {
            file.seekg(static_cast<std::streamoff>(ph.offset), std::ios::beg);
            if (!file.read(reinterpret_cast<char *>(dest), ph.filesz))
            {
                std::cerr << "Failed to read ELF segment " << i << " payload." << std::endl;
                return false;
            }
        }

        if (ph.memsz > ph.filesz)
        {
            std::memset(dest + ph.filesz, 0, ph.memsz - ph.filesz);
        }

        RUNTIME_LOG("Loading segment: 0x" << std::hex << ph.vaddr
                                          << " - 0x" << (static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.memsz))
                                          << " (filesz: 0x" << ph.filesz
                                          << ", memsz: 0x" << ph.memsz << ")"
                                          << std::dec << std::endl);

        if (!scratch)
        {
            maxLoadedRdramEnd = std::max(maxLoadedRdramEnd, static_cast<uint32_t>(segmentMemEnd));
        }

        if (ph.flags & 0x1u) // PF_X
        {
            const uint64_t execEnd = static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.filesz);
            if (execEnd <= std::numeric_limits<uint32_t>::max())
            {
                m_memory.registerCodeRegion(ph.vaddr, static_cast<uint32_t>(execEnd));
            }
        }

        loadedAnySegment = true;
        moduleBase = std::min(moduleBase, ph.vaddr);
        const uint64_t segmentVirtualEnd = static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.memsz);
        const uint32_t clampedVirtualEnd =
            (segmentVirtualEnd > std::numeric_limits<uint32_t>::max())
                ? std::numeric_limits<uint32_t>::max()
                : static_cast<uint32_t>(segmentVirtualEnd);
        moduleEnd = std::max(moduleEnd, clampedVirtualEnd);
    }

    if (!loadedAnySegment)
    {
        std::cerr << "ELF contains no loadable PT_LOAD segments." << std::endl;
        return false;
    }

    if (maxLoadedRdramEnd > PS2_RAM_SIZE)
    {
        maxLoadedRdramEnd = PS2_RAM_SIZE;
    }

    const uint32_t paddedEnd = (maxLoadedRdramEnd > (PS2_RAM_SIZE - kGuestHeapSafetyPad))
                                   ? PS2_RAM_SIZE
                                   : (maxLoadedRdramEnd + kGuestHeapSafetyPad);
    const uint32_t suggestedHeapBase = alignGuestHeapValue(paddedEnd, kGuestHeapDefaultAlignment);
    {
        std::lock_guard<std::mutex> lock(m_guestHeapMutex);
        if (!m_guestHeapConfigured)
        {
            const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
            m_guestHeapSuggestedBase = std::min(suggestedHeapBase, hardLimit);
            m_guestHeapBase = m_guestHeapSuggestedBase;
            m_guestHeapEnd = m_guestHeapSuggestedBase;
            m_guestHeapLimit = hardLimit;
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
        m_asyncCallbackStackFloor = ps2x::kernel_memory::kCallbackStackFloor;
        m_asyncCallbackStackTop = ps2x::kernel_memory::kCallbackStackTop;
    }

    LoadedModule module;
    module.name = elfPath.substr(elfPath.find_last_of("/\\") + 1);
    module.baseAddress = (moduleBase == std::numeric_limits<uint32_t>::max()) ? 0x00100000u : moduleBase;
    module.size = (moduleEnd > module.baseAddress) ? static_cast<size_t>(moduleEnd - module.baseAddress) : 0u;
    module.active = true;

    m_loadedModules.push_back(module);

    uint32_t elfCrc32 = 0u;
    const bool elfCrc32Valid = computeFileCrc32(elfPath, elfCrc32);
    if (!elfCrc32Valid)
    {
        std::cerr << "[ps2xIOP] failed to compute ELF CRC32 for '" << elfPath << "'" << std::endl;
    }
    ps2x::iop::GameIdentity identity;
    identity.elfName = module.name;
    identity.entryPoint = m_cpuContext.pc;
    identity.crc32 = elfCrc32;
    std::string romError;
    if (!m_romDevice.configure(identity, &romError))
    {
        std::cerr << "[ROM0] failed to configure profile: " << romError << std::endl;
        return false;
    }

    m_iopSubsystem->reset();

    ps2_game_overrides::applyMatching(*this,
                                      elfPath,
                                      m_cpuContext.pc,
                                      elfCrc32,
                                      elfCrc32Valid);

    RUNTIME_LOG("ELF file loaded successfully. Entry point: 0x" << std::hex << m_cpuContext.pc << std::dec);
    return true;
}

const PS2Runtime::IoPaths &PS2Runtime::getIoPaths()
{
    return runtimeIoPaths();
}

void PS2Runtime::setIoPaths(const IoPaths &paths)
{
    IoPaths normalized = paths;
    normalized.elfPath = normalizeAbsolutePath(normalized.elfPath);
    normalized.elfDirectory = normalizeAbsolutePath(normalized.elfDirectory);
    normalized.hostRoot = normalizeAbsolutePath(normalized.hostRoot);
    normalized.cdRoot = normalizeAbsolutePath(normalized.cdRoot);
    normalized.mcRoot = normalizeAbsolutePath(normalized.mcRoot);
    normalized.cdImage = normalizeAbsolutePath(normalized.cdImage);

    if (normalized.elfDirectory.empty() && !normalized.elfPath.empty())
    {
        normalized.elfDirectory = normalized.elfPath.parent_path();
    }

    if (normalized.hostRoot.empty())
    {
        normalized.hostRoot = normalized.elfDirectory;
    }
    if (normalized.cdRoot.empty())
    {
        normalized.cdRoot = normalized.elfDirectory;
    }
    if (normalized.mcRoot.empty())
    {
        normalized.mcRoot = normalized.elfDirectory / "mc0";
    }

    runtimeIoPaths() = normalized;
}

void PS2Runtime::configureIoPathsFromElf(const std::string &elfPath)
{
    IoPaths paths = runtimeIoPaths();
    paths.elfPath = normalizeAbsolutePath(std::filesystem::path(elfPath));
    if (!paths.elfPath.empty())
    {
        paths.elfDirectory = paths.elfPath.parent_path();
    }

    if (!paths.elfDirectory.empty())
    {
        paths.hostRoot = paths.elfDirectory;
        paths.cdRoot = paths.elfDirectory;
        paths.mcRoot = paths.elfDirectory / "mc0";
    }

    setIoPaths(paths);
}

namespace
{
    bool generatedFunctionTableSlot(uint32_t address, uint32_t &slot)
    {
        if ((address & 3u) != 0u || g_ps2RecompiledFunctionTableSlotCount == 0u)
        {
            return false;
        }

        if (address < g_ps2RecompiledFunctionTableBase || address >= g_ps2RecompiledFunctionTableEnd)
        {
            return false;
        }

        const uint32_t offset = address - g_ps2RecompiledFunctionTableBase;
        slot = offset >> 2;
        return slot < g_ps2RecompiledFunctionTableSlotCount;
    }
}

bool PS2Runtime::replaceFunction(uint32_t address, RecompiledFunction func)
{
    uint32_t slot = 0u;
    if (!generatedFunctionTableSlot(address, slot))
    {
        std::cerr << "[function-table] cannot replace guest PC 0x" << std::hex << address
                  << ": outside generated dense table [0x" << g_ps2RecompiledFunctionTableBase
                  << ", 0x" << g_ps2RecompiledFunctionTableEnd << ")"
                  << std::dec << std::endl;
        return false;
    }

    g_ps2RecompiledFunctionTable[slot] = func;
    return true;
}

bool PS2Runtime::registerFunction(uint32_t address, RecompiledFunction func)
{
    return replaceFunction(address, func);
}

bool PS2Runtime::hasFunction(uint32_t address) const
{
    uint32_t slot = 0u;
    return generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr;
}

const char *describeGuestBranchKind(PS2Runtime::GuestBranchKind kind)
{
    switch (kind)
    {
    case PS2Runtime::GuestBranchKind::DirectJump:
        return "DirectJump";
    case PS2Runtime::GuestBranchKind::DirectCall:
        return "DirectCall";
    case PS2Runtime::GuestBranchKind::IndirectJump:
        return "IndirectJump";
    case PS2Runtime::GuestBranchKind::IndirectCall:
        return "IndirectCall";
    case PS2Runtime::GuestBranchKind::Return:
        return "Return";
    default:
        return "Unknown";
    }
}

void ps2xTraceSchedulerDispatch(R5900Context *ctx)
{
    pushBranchEvent(3u, 0u, ctx->pc, ctx, 0u);
}

PS2Runtime::RecompiledFunction PS2Runtime::lookupFunction(uint32_t address)
{
    pushDispatchPc(address);

    uint32_t slot = 0u;
    if (generatedFunctionTableSlot(address, slot))
    {
        RecompiledFunction fn = g_ps2RecompiledFunctionTable[slot];
        if (fn != nullptr)
        {
            return fn;
        }
    }

    std::cerr << "Error: No exact recompiled function for guest PC 0x" << std::hex << address
              << " tableBase=0x" << g_ps2RecompiledFunctionTableBase
              << " tableEnd=0x" << g_ps2RecompiledFunctionTableEnd
              << " codeRegion=" << (m_memory.isCodeAddress(address) ? "yes" : "no")
              << " trace=" << formatDispatchHistory()
              << std::dec << std::endl;

    static RecompiledFunction missingFunction = [](uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t badPc = ctx->pc;
        runtime->reportMissingFunction(rdram,
                                       ctx,
                                       badPc,
                                       0u,
                                       PS2Runtime::GuestBranchKind::IndirectJump,
                                       "dispatch");
    };

    return missingFunction;
}

void PS2Runtime::setMissingFunctionPolicy(MissingFunctionPolicy policy)
{
    m_missingFunctionPolicy.store(static_cast<uint32_t>(policy), std::memory_order_release);
}

PS2Runtime::MissingFunctionPolicy PS2Runtime::missingFunctionPolicy() const
{
    return static_cast<MissingFunctionPolicy>(m_missingFunctionPolicy.load(std::memory_order_acquire));
}

void PS2Runtime::resetMissingFunctionReportOnce()
{
    m_missingFunctionReported.store(false, std::memory_order_release);
}

void PS2Runtime::reportMissingFunction(uint8_t *rdram,
                                       R5900Context *ctx,
                                       uint32_t targetPc,
                                       uint32_t sourcePc,
                                       GuestBranchKind kind,
                                       const char *debugName)
{
    const MissingFunctionPolicy policy = missingFunctionPolicy();
    const bool firstReport = !m_missingFunctionReported.exchange(true, std::memory_order_acq_rel);

    const uint32_t pc = ctx->pc;
    const uint32_t ra = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[31], 0));
    const uint32_t sp = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[29], 0));
    const uint32_t gp = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[28], 0));
    const uint32_t a0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[4], 0));
    const uint32_t a1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[5], 0));
    const uint32_t a2 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[6], 0));
    const uint32_t a3 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[7], 0));
    const uint32_t s0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[16], 0));
    const uint32_t s1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[17], 0));
    const uint32_t v0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[2], 0));
    const uint32_t v1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[3], 0));

    auto readGuestU32At = [rdram](uint32_t addr, uint32_t &out) -> bool
    {
        // TODO this !rdram exist only because of test fix those test later
        if (!rdram || addr > PS2_RAM_SIZE - sizeof(uint32_t))
        {
            out = 0u;
            return false;
        }

        std::memcpy(&out, rdram + addr, sizeof(uint32_t));
        return true;
    };

    auto readGuestU32Offset = [&readGuestU32At](uint32_t base, uint32_t offset, uint32_t &out) -> bool
    {
        if (base > PS2_RAM_SIZE - sizeof(uint32_t) || offset > PS2_RAM_SIZE - sizeof(uint32_t) - base)
        {
            out = 0u;
            return false;
        }

        return readGuestU32At(base + offset, out);
    };

    uint32_t a0Word0 = 0u;
    uint32_t a0Word4 = 0u;
    uint32_t a0Word8 = 0u;
    uint32_t a0WordC = 0u;
    const bool a0Readable =
        readGuestU32Offset(a0, 0x00u, a0Word0) &&
        readGuestU32Offset(a0, 0x04u, a0Word4) &&
        readGuestU32Offset(a0, 0x08u, a0Word8) &&
        readGuestU32Offset(a0, 0x0cu, a0WordC);

    uint32_t s0Word0 = 0u;
    uint32_t s0Word4 = 0u;
    uint32_t s0Word8 = 0u;
    uint32_t s0WordC = 0u;
    const bool s0Readable =
        readGuestU32Offset(s0, 0x00u, s0Word0) &&
        readGuestU32Offset(s0, 0x04u, s0Word4) &&
        readGuestU32Offset(s0, 0x08u, s0Word8) &&
        readGuestU32Offset(s0, 0x0cu, s0WordC);

    uint32_t recordWord0 = 0u;
    uint32_t recordWord4 = 0u;
    uint32_t recordWord8 = 0u;
    uint32_t recordWordC = 0u;
    const bool recordReadable =
        s0Readable && s0Word4 != 0u &&
        readGuestU32Offset(s0Word4, 0x00u, recordWord0) &&
        readGuestU32Offset(s0Word4, 0x04u, recordWord4) &&
        readGuestU32Offset(s0Word4, 0x08u, recordWord8) &&
        readGuestU32Offset(s0Word4, 0x0cu, recordWordC);

    uint32_t vtableSlot0 = 0u;
    uint32_t vtableSlot4 = 0u;
    uint32_t vtableSlot8 = 0u;
    uint32_t vtableSlotC = 0u;
    const bool vtableReadable =
        a0Readable && a0Word0 != 0u &&
        readGuestU32Offset(a0Word0, 0x00u, vtableSlot0) &&
        readGuestU32Offset(a0Word0, 0x04u, vtableSlot4) &&
        readGuestU32Offset(a0Word0, 0x08u, vtableSlot8) &&
        readGuestU32Offset(a0Word0, 0x0cu, vtableSlotC);

    if (firstReport)
    {
        std::ostringstream oss;
        oss << "[guest-branch:missing-target] kind=" << describeGuestBranchKind(kind)
            << " op=" << (debugName ? debugName : "<unknown>")
            << " source=0x" << std::hex << sourcePc
            << " target=0x" << targetPc
            << " pc=0x" << pc
            << " ra=0x" << ra
            << " sp=0x" << sp
            << " gp=0x" << gp
            << " a0=0x" << a0
            << " a1=0x" << a1
            << " a2=0x" << a2
            << " a3=0x" << a3
            << " s0=0x" << s0
            << " s1=0x" << s1
            << " v0=0x" << v0
            << " v1=0x" << v1
            << " a0Readable=" << (a0Readable ? "yes" : "no")
            << " a0[0]=0x" << a0Word0
            << " a0[4]=0x" << a0Word4
            << " a0[8]=0x" << a0Word8
            << " a0[c]=0x" << a0WordC
            << " s0Readable=" << (s0Readable ? "yes" : "no")
            << " s0[0]=0x" << s0Word0
            << " s0[4]=0x" << s0Word4
            << " s0[8]=0x" << s0Word8
            << " s0[c]=0x" << s0WordC
            << " recordReadable=" << (recordReadable ? "yes" : "no")
            << " record[0]=0x" << recordWord0
            << " record[4]=0x" << recordWord4
            << " record[8]=0x" << recordWord8
            << " record[c]=0x" << recordWordC
            << " vtableReadable=" << (vtableReadable ? "yes" : "no")
            << " vtbl[0]=0x" << vtableSlot0
            << " vtbl[4]=0x" << vtableSlot4
            << " vtbl[8]=0x" << vtableSlot8
            << " vtbl[c]=0x" << vtableSlotC
            << " codeRegion=" << (m_memory.isCodeAddress(targetPc) ? "yes" : "no")
            << " policy=" << static_cast<uint32_t>(policy)
            << " trace=" << formatDispatchHistory()
            << std::dec;

        static std::mutex s_missingFunctionLogMutex;
        {
            std::lock_guard<std::mutex> lock(s_missingFunctionLogMutex);
            std::cerr << oss.str() << std::endl;
        }
        dumpBranchTrace();
        if (const char *dumpPath = std::getenv("PS2X_DUMP_RAM_ON_MISSING"); dumpPath && *dumpPath && rdram)
        {
            if (FILE *file = std::fopen(dumpPath, "wb"))
            {
                std::fwrite(rdram, 1, PS2_RAM_SIZE, file);
                std::fclose(file);
            }
        }
    }

    if (firstReport && policy == MissingFunctionPolicy::BreakOnce)
    {
#if defined(_MSC_VER)
        __debugbreak();
#endif // TODO others breakpoints
    }

    if (ctx)
    {
        ctx->pc = targetPc;
    }

    if (policy == MissingFunctionPolicy::Stop)
    {
        requestStop();
    }
}

bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,
                                     R5900Context *ctx,
                                     uint32_t targetPc,
                                     uint32_t sourcePc,
                                     uint32_t fallthroughPc,
                                     GuestBranchKind kind,
                                     const char *debugName)
{
    ctx->pc = targetPc;
    const bool isCall = (kind == GuestBranchKind::DirectCall || kind == GuestBranchKind::IndirectCall);

    // Every inter-function transfer is also a deterministic EE safe point.
    // Backward edges inside generated functions use eeCheckpointDue(), while
    // this charge bounds straight-line call chains that have no local loop.
    if (m_eeScheduler && m_eeScheduler->checkpointDue(EeScheduler::kGuestDispatchCycles))
    {
        return false;
    }

    if (!isCall)
    {
        pushBranchEvent(2u, sourcePc, targetPc, ctx, 0u);
        ++g_guestJumpSerial;
        if (!hasFunction(targetPc))
        {
            reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);
        }

        ctx->pc = targetPc;
        return false;
    }

    RecompiledFunction targetFn = nullptr;
    if (g_singleLookup)
    {
        uint32_t slot = 0u;
        if (generatedFunctionTableSlot(targetPc, slot))
            targetFn = g_ps2RecompiledFunctionTable[slot];
    }
    else if (hasFunction(targetPc))
        targetFn = lookupFunction(targetPc);
    if (!targetFn)
    {
        reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);

        const MissingFunctionPolicy policy = missingFunctionPolicy();

        if (policy == MissingFunctionPolicy::SkipCallDebug && isCall)
        {
            ctx->pc = fallthroughPc;
            return true;
        }

        if (policy == MissingFunctionPolicy::ContinueToTarget)
        {
            ctx->pc = targetPc;
            return false;
        }

        return false;
    }

    if (g_singleLookup)
        pushDispatchPc(targetPc);
    const uint32_t entryPc = ctx->pc;
    const uint64_t jumpSerial = g_guestJumpSerial;
    pushBranchEvent(0u, sourcePc, targetPc, ctx, fallthroughPc);
    targetFn(rdram, ctx, this);
    pushBranchEvent(1u, targetPc, ctx->pc, ctx, fallthroughPc);

    if (m_eeScheduler->transferPending() || m_eeScheduler->unwinding() || isStopRequested() || ctx->pc == 0u)
    {
        return false;
    }

    if (ctx->pc == entryPc && jumpSerial == g_guestJumpSerial)
    {
        ctx->pc = fallthroughPc;
    }

    return ctx->pc == fallthroughPc;
}

// For the decompilation's random test (rc_decomp.cpp): counts the loads and stores the memory map could not serve (an
// address in KSEG2/3 with no TLB entry, or nothing mapped), each of which raises an address error. A run of an original
// that raised one did what a console would take an exception on, so its result is not one to compare.
std::atomic<uint64_t> g_ps2AddressErrors{0};

void PS2Runtime::SignalException(R5900Context *ctx, PS2Exception exception)
{
    if (exception == EXCEPTION_ADDRESS_ERROR_LOAD || exception == EXCEPTION_ADDRESS_ERROR_STORE || exception == EXCEPTION_TLB_REFILL)
        g_ps2AddressErrors.fetch_add(1, std::memory_order_relaxed);
    if (exception == EXCEPTION_INTEGER_OVERFLOW)
    {
        HandleIntegerOverflow(ctx);
        return;
    }

    raiseCop0Exception(ctx, static_cast<uint32_t>(exception),
                       exception == EXCEPTION_TLB_REFILL);
}

void PS2Runtime::executeVU0Microprogram(uint8_t *rdram, R5900Context *ctx, uint32_t address)
{
    (void)rdram;

    uint8_t *const vu0Code = m_memory.getVU0Code();
    uint8_t *const vu0Data = m_memory.getVU0Data();
    const uint32_t startPC = address & ~0x7u;

    if (!vu0Code || !vu0Data || startPC + 8u > PS2_VU0_CODE_SIZE)
    {
        seedVu0IdleSuccess(ctx);
        return;
    }

    m_vu0.reset();
    copyVu0ContextToState(ctx, m_vu0.state());
    m_vu0.execute(vu0Code, PS2_VU0_CODE_SIZE,
                  vu0Data, PS2_VU0_DATA_SIZE,
                  m_gs, &m_memory,
                  startPC, 0u, ctx->vu0_itop, 4096);
    copyVu0StateToContext(m_vu0.state(), ctx);
}

void PS2Runtime::vu0StartMicroProgram(uint8_t *rdram, R5900Context *ctx, uint32_t address)
{
    // VCALLMS and VCALLMSR both route here.
    executeVU0Microprogram(rdram, ctx, address);
}

bool PS2Runtime::handleSyscall(uint8_t *rdram, R5900Context *ctx)
{
    return handleSyscall(rdram, ctx, 0);
}

bool PS2Runtime::handleSyscall(uint8_t *rdram, R5900Context *ctx, uint32_t encodedSyscallId)
{
    if (ctx->in_delay_slot)
    {
        throw std::runtime_error("Attempted to execute a syscall inside a branch delay slot! "
                                 "This breaks the atomic basic block model and is structurally unsupported by the emulator.");
    }

    const uint32_t syscallId = (encodedSyscallId != 0u)
                                   ? encodedSyscallId
                                   : getRegU32(ctx, 3); // $v1 / $3 is the EE kernel syscall number

    EeScheduler::DeferredTransferScope deferTransfers(*m_eeScheduler);
    if (!ps2_syscalls::dispatchNumericSyscall(syscallId, rdram, ctx, this))
    {
        ps2_syscalls::TODO(rdram, ctx, this, encodedSyscallId);
    }
    return !m_eeScheduler->transferPending();
}

void PS2Runtime::handleBreak(uint8_t *rdram, R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_BREAKPOINT);
}

void PS2Runtime::drainCompletedDmacHandlers(uint8_t *rdram)
{
    for (uint32_t cause : m_memory.consumeCompletedDmacCauses())
    {
        ps2_syscalls::dispatchDmacHandlersForCause(rdram, this, cause);
    }
}

void PS2Runtime::handleTrap(uint8_t *rdram, R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_TRAP);
}

void PS2Runtime::handleTLBR(uint8_t *rdram, R5900Context *ctx)
{
    uint32_t vpn = 0;
    uint32_t pfn = 0;
    uint32_t mask = 0;
    bool valid = false;

    const uint32_t index = ctx->cop0_index & 0x3Fu;
    if (!m_memory.tlbRead(index, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    // Preserve low ASID bits in EntryHi.
    ctx->cop0_entryhi = (ctx->cop0_entryhi & 0x00000FFFu) | (vpn & 0xFFFFF000u);
    ctx->cop0_entrylo0 = (ctx->cop0_entrylo0 & ~0x03FFFFC2u) |
                         ((pfn & 0x000FFFFFu) << 6) |
                         (valid ? 0x2u : 0u);
    ctx->cop0_pagemask = mask & 0x01FFE000u;
}

void PS2Runtime::handleTLBWI(uint8_t *rdram, R5900Context *ctx)
{
    const uint32_t index = ctx->cop0_index & 0x3Fu;
    const uint32_t vpn = ctx->cop0_entryhi & 0xFFFFF000u;
    const uint32_t pfn = (ctx->cop0_entrylo0 >> 6) & 0x000FFFFFu;
    const uint32_t mask = ctx->cop0_pagemask & 0x01FFE000u;
    const bool valid = (ctx->cop0_entrylo0 & 0x2u) != 0u;

    if (!m_memory.tlbWrite(index, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
    }
}

void PS2Runtime::handleTLBWR(uint8_t *rdram, R5900Context *ctx)
{
    const uint32_t entryCount = static_cast<uint32_t>(m_memory.tlbEntryCount());
    if (entryCount == 0)
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    const uint32_t wired = std::min(ctx->cop0_wired, entryCount - 1);
    uint32_t random = ctx->cop0_random % entryCount;
    if (random < wired)
    {
        random = wired;
    }

    const uint32_t vpn = ctx->cop0_entryhi & 0xFFFFF000u;
    const uint32_t pfn = (ctx->cop0_entrylo0 >> 6) & 0x000FFFFFu;
    const uint32_t mask = ctx->cop0_pagemask & 0x01FFE000u;
    const bool valid = (ctx->cop0_entrylo0 & 0x2u) != 0u;

    if (!m_memory.tlbWrite(random, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    // Keep COP0 bookkeeping in sync with the selected slot.
    ctx->cop0_index = (ctx->cop0_index & ~0x3Fu) | (random & 0x3Fu);
    ctx->cop0_random = (random <= wired) ? (entryCount - 1) : (random - 1);
}

void PS2Runtime::handleTLBP(uint8_t *rdram, R5900Context *ctx)
{
    const int32_t index = m_memory.tlbProbe(ctx->cop0_entryhi & 0xFFFFF000u);
    if (index >= 0)
    {
        ctx->cop0_index = (ctx->cop0_index & ~0x8000003Fu) |
                          (static_cast<uint32_t>(index) & 0x3Fu);
    }
    else
    {
        // MIPS sets probe failure bit (P) in Index[31].
        ctx->cop0_index |= 0x80000000u;
    }
}

void PS2Runtime::clearLLBit(R5900Context *ctx)
{
    // LL/SC reservation is tracked separately from COP0 Status.
    ctx->llbit = 0;
    ctx->lladdr = 0;
}

uint32_t PS2Runtime::alignGuestHeapValue(uint32_t value, uint32_t alignment)
{
    if (alignment == 0)
    {
        return value;
    }

    const uint32_t mask = alignment - 1u;
    if (value > (std::numeric_limits<uint32_t>::max() - mask))
    {
        return std::numeric_limits<uint32_t>::max();
    }
    return (value + mask) & ~mask;
}

bool PS2Runtime::isGuestHeapAlignmentValid(uint32_t alignment)
{
    return alignment != 0u && (alignment & (alignment - 1u)) == 0u;
}

uint32_t PS2Runtime::normalizeGuestHeapAlignment(uint32_t alignment)
{
    if (!isGuestHeapAlignmentValid(alignment))
    {
        return kGuestHeapDefaultAlignment;
    }
    return std::max(alignment, kGuestHeapDefaultAlignment);
}

uint32_t PS2Runtime::clampGuestHeapBase(uint32_t guestBase) const
{
    uint32_t normalized = guestBase;
    if (normalized >= PS2_RAM_SIZE)
    {
        normalized &= PS2_RAM_MASK;
    }
    const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    return std::min(normalized, hardLimit);
}

uint32_t PS2Runtime::clampGuestHeapLimit(uint32_t guestLimit) const
{
    const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    if (guestLimit == 0u || guestLimit > hardLimit)
    {
        return hardLimit;
    }
    return guestLimit;
}

void PS2Runtime::resetGuestHeapLocked(uint32_t guestBase, uint32_t guestLimit)
{
    uint32_t base = alignGuestHeapValue(clampGuestHeapBase(guestBase), kGuestHeapDefaultAlignment);
    uint32_t limit = clampGuestHeapLimit(guestLimit);
    if (base == 0u)
    {
        const uint32_t fallbackBase = (m_guestHeapSuggestedBase != 0u) ? m_guestHeapSuggestedBase : kGuestHeapDefaultBase;
        base = alignGuestHeapValue(clampGuestHeapBase(fallbackBase), kGuestHeapDefaultAlignment);
    }

    if (limit <= base)
    {
        base = alignGuestHeapValue(clampGuestHeapBase(m_guestHeapSuggestedBase), kGuestHeapDefaultAlignment);
        limit = clampGuestHeapLimit(0u);
    }

    if (limit <= base)
    {
        base = 0u;
        limit = 0u;
    }

    m_guestHeapBlocks.clear();
    if (limit > base)
    {
        m_guestHeapBlocks.push_back({base, limit - base, true});
    }

    m_guestHeapBase = base;
    m_guestHeapEnd = base;
    m_guestHeapLimit = limit;
    m_guestHeapConfigured = true;
}

void PS2Runtime::ensureGuestHeapInitializedLocked()
{
    if (m_guestHeapConfigured)
    {
        return;
    }

    const uint32_t suggested = (m_guestHeapSuggestedBase == 0u) ? kGuestHeapDefaultBase : m_guestHeapSuggestedBase;
    resetGuestHeapLocked(suggested, clampGuestHeapLimit(0u));
}

int32_t PS2Runtime::findGuestHeapBlockIndexLocked(uint32_t guestAddr) const
{
    const uint32_t normalizedAddr = guestAddr & PS2_RAM_MASK;
    for (size_t i = 0; i < m_guestHeapBlocks.size(); ++i)
    {
        const GuestHeapBlock &block = m_guestHeapBlocks[i];
        if (!block.free && block.addr == normalizedAddr)
        {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

uint32_t PS2Runtime::allocateGuestBlockLocked(uint32_t size, uint32_t alignment)
{
    if (size == 0u)
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    if (size > (std::numeric_limits<uint32_t>::max() - (kGuestHeapDefaultAlignment - 1u)))
    {
        return 0u;
    }

    const uint32_t allocSize = alignGuestHeapValue(size, kGuestHeapDefaultAlignment);
    if (allocSize == 0u)
    {
        return 0u;
    }

    for (size_t i = 0; i < m_guestHeapBlocks.size(); ++i)
    {
        const GuestHeapBlock block = m_guestHeapBlocks[i];
        if (!block.free)
        {
            continue;
        }

        const uint64_t blockStart = block.addr;
        const uint64_t blockEnd = blockStart + static_cast<uint64_t>(block.size);
        const uint32_t alignedAddr = alignGuestHeapValue(block.addr, normalizedAlignment);
        if (alignedAddr < block.addr)
        {
            continue;
        }

        const uint64_t alignedStart = alignedAddr;
        if (alignedStart > blockEnd)
        {
            continue;
        }

        const uint64_t allocEnd = alignedStart + static_cast<uint64_t>(allocSize);
        if (allocEnd > blockEnd)
        {
            continue;
        }

        const uint32_t prefixSize = static_cast<uint32_t>(alignedStart - blockStart);
        const uint32_t suffixSize = static_cast<uint32_t>(blockEnd - allocEnd);

        std::vector<GuestHeapBlock> replacement;
        replacement.reserve(3);
        if (prefixSize > 0u)
        {
            replacement.push_back({block.addr, prefixSize, true});
        }
        replacement.push_back({alignedAddr, allocSize, false});
        if (suffixSize > 0u)
        {
            replacement.push_back({static_cast<uint32_t>(allocEnd), suffixSize, true});
        }

        m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i));
        m_guestHeapBlocks.insert(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i),
                                 replacement.begin(),
                                 replacement.end());

        m_guestHeapEnd = std::max(m_guestHeapEnd, static_cast<uint32_t>(allocEnd));
        return alignedAddr;
    }

    return 0u;
}

void PS2Runtime::coalesceGuestHeapLocked()
{
    if (m_guestHeapBlocks.empty())
    {
        return;
    }

    size_t i = 1;
    while (i < m_guestHeapBlocks.size())
    {
        GuestHeapBlock &prev = m_guestHeapBlocks[i - 1];
        GuestHeapBlock &curr = m_guestHeapBlocks[i];
        const uint64_t prevEnd = static_cast<uint64_t>(prev.addr) + static_cast<uint64_t>(prev.size);
        if (prev.free && curr.free && prevEnd == curr.addr)
        {
            prev.size += curr.size;
            m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
}

void PS2Runtime::freeGuestBlockLocked(uint32_t guestAddr)
{
    const int32_t index = findGuestHeapBlockIndexLocked(guestAddr);
    if (index < 0)
    {
        return;
    }

    m_guestHeapBlocks[static_cast<size_t>(index)].free = true;
    coalesceGuestHeapLocked();
}

void PS2Runtime::configureGuestHeap(uint32_t guestBase, uint32_t guestLimit)
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    uint32_t normalizedBase = alignGuestHeapValue(clampGuestHeapBase(guestBase), kGuestHeapDefaultAlignment);
    if (normalizedBase == 0u)
    {
        normalizedBase = (m_guestHeapSuggestedBase != 0u) ? m_guestHeapSuggestedBase : kGuestHeapDefaultBase;
    }
    m_guestHeapSuggestedBase = normalizedBase;
    resetGuestHeapLocked(normalizedBase, guestLimit);
}

uint32_t PS2Runtime::guestMalloc(uint32_t size, uint32_t alignment)
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();
    return allocateGuestBlockLocked(size, alignment);
}

uint32_t PS2Runtime::guestCalloc(uint32_t count, uint32_t size, uint32_t alignment)
{
    if (count == 0u || size == 0u)
    {
        return 0u;
    }
    if (count > (std::numeric_limits<uint32_t>::max() / size))
    {
        return 0u;
    }

    const uint32_t totalSize = count * size;
    const uint32_t guestAddr = guestMalloc(totalSize, alignment);
    if (guestAddr != 0u)
    {
        uint8_t *rdram = m_memory.getRDRAM();
        if (rdram)
        {
            uint32_t physAddr = guestAddr & PS2_RAM_MASK;
            if (physAddr + totalSize <= PS2_RAM_SIZE)
                std::memset(rdram + physAddr, 0, totalSize);
        }
    }

    return guestAddr;
}

uint32_t PS2Runtime::guestRealloc(uint32_t guestAddr, uint32_t newSize, uint32_t alignment)
{
    if (guestAddr == 0u)
    {
        return guestMalloc(newSize, alignment);
    }
    if (newSize == 0u)
    {
        guestFree(guestAddr);
        return 0u;
    }

    if (newSize > (std::numeric_limits<uint32_t>::max() - (kGuestHeapDefaultAlignment - 1u)))
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    const uint32_t requestedSize = alignGuestHeapValue(newSize, kGuestHeapDefaultAlignment);

    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();

    const int32_t index = findGuestHeapBlockIndexLocked(guestAddr);
    if (index < 0)
    {
        return 0u;
    }

    const size_t blockIndex = static_cast<size_t>(index);
    const uint32_t oldAddr = m_guestHeapBlocks[blockIndex].addr;
    const uint32_t oldSize = m_guestHeapBlocks[blockIndex].size;

    if (requestedSize <= oldSize)
    {
        if (requestedSize < oldSize)
        {
            const uint32_t tailAddr = oldAddr + requestedSize;
            const uint32_t tailSize = oldSize - requestedSize;
            m_guestHeapBlocks[blockIndex].size = requestedSize;
            m_guestHeapBlocks.insert(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(blockIndex + 1u),
                                     GuestHeapBlock{tailAddr, tailSize, true});
            coalesceGuestHeapLocked();
        }
        return oldAddr;
    }

    if (blockIndex + 1u < m_guestHeapBlocks.size())
    {
        GuestHeapBlock &next = m_guestHeapBlocks[blockIndex + 1u];
        const uint64_t blockEnd = static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].addr) +
                                  static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].size);
        if (next.free && blockEnd == next.addr)
        {
            const uint64_t combined = static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].size) +
                                      static_cast<uint64_t>(next.size);
            if (combined >= requestedSize)
            {
                const uint32_t extraNeeded = requestedSize - m_guestHeapBlocks[blockIndex].size;
                m_guestHeapBlocks[blockIndex].size = requestedSize;
                if (next.size == extraNeeded)
                {
                    m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(blockIndex + 1u));
                }
                else
                {
                    next.addr += extraNeeded;
                    next.size -= extraNeeded;
                }
                m_guestHeapEnd = std::max(m_guestHeapEnd, oldAddr + requestedSize);
                return oldAddr;
            }
        }
    }

    const uint32_t newAddr = allocateGuestBlockLocked(newSize, normalizedAlignment);
    if (newAddr == 0u)
    {
        return 0u;
    }

    uint8_t *rdram = m_memory.getRDRAM();
    if (rdram)
    {
        const uint32_t copyBytes = std::min(oldSize, newSize);
        uint32_t dstPhys = newAddr & PS2_RAM_MASK;
        uint32_t srcPhys = oldAddr & PS2_RAM_MASK;
        if (dstPhys + copyBytes <= PS2_RAM_SIZE && srcPhys + copyBytes <= PS2_RAM_SIZE)
            std::memmove(rdram + dstPhys, rdram + srcPhys, copyBytes);
    }

    freeGuestBlockLocked(oldAddr);
    return newAddr;
}

void PS2Runtime::guestFree(uint32_t guestAddr)
{
    if (guestAddr == 0u)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();
    freeGuestBlockLocked(guestAddr);
}

uint32_t PS2Runtime::guestHeapBase() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapBase : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::guestHeapEnd() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapEnd : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::guestHeapLimit() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapLimit : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::reserveAsyncCallbackStack(uint32_t size, uint32_t alignment)
{
    if (size == 0u)
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    const uint32_t allocSize = alignGuestHeapValue(size, kGuestHeapDefaultAlignment);
    if (allocSize == 0u)
    {
        return 0u;
    }

    std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
    uint32_t top = m_asyncCallbackStackTop;
    if (top > PS2_RAM_SIZE)
    {
        top = PS2_RAM_SIZE;
    }
    top &= ~(kGuestHeapDefaultAlignment - 1u);

    if (top <= allocSize)
    {
        return 0u;
    }

    uint32_t base = top - allocSize;
    base &= ~(normalizedAlignment - 1u);
    if (base < m_asyncCallbackStackFloor || base >= top)
    {
        return 0u;
    }

    m_asyncCallbackStackTop = base;
    return top - 0x10u;
}

uint8_t PS2Runtime::Load8(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read8(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint16_t PS2Runtime::Load16(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read16(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint32_t PS2Runtime::Load32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read32(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint64_t PS2Runtime::Load64(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read64(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

__m128i PS2Runtime::Load128(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read128(vaddr & ~0xFu);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return _mm_setzero_si128();
    }
}

void PS2Runtime::Store8(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint8_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 1u, value, 0u, "WRITE8", ctx);
    try
    {
        m_memory.write8(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store16(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint16_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 2u, value, 0u, "WRITE16", ctx);
    try
    {
        m_memory.write16(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

// For the decompilation's offline oracle (rc_oracle): sees each 32-bit store the runtime sends to hardware, and drops
// it if the hook returns true. Null (the default) costs one test per hardware store.
bool (*g_ps2HardwareStoreHook)(uint32_t address, uint32_t value) = nullptr;

void PS2Runtime::Store32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint32_t value)
{
    if (g_ps2HardwareStoreHook && g_ps2HardwareStoreHook(vaddr, value))
        return;
    if (ps2x::gssurvey::enabled())
        ps2x::gssurvey::noteStoreCaller(getRegU32(ctx, 31));
    if (ps2x::capture::g_hooks)
        ps2x::capture::g_storeCallerRa = getRegU32(ctx, 31);
    ps2TraceGuestWrite(rdram, vaddr, 4u, value, 0u, "WRITE32", ctx);
    try
    {
        m_memory.write32(vaddr, value);
        drainCompletedDmacHandlers(rdram);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store64(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint64_t value)
{
    if (ps2x::gssurvey::enabled())
        ps2x::gssurvey::noteStoreCaller(getRegU32(ctx, 31));
    if (ps2x::capture::g_hooks)
        ps2x::capture::g_storeCallerRa = getRegU32(ctx, 31);
    ps2TraceGuestWrite(rdram, vaddr, 8u, value, 0u, "WRITE64", ctx);
    try
    {
        m_memory.write64(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store128(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, __m128i value)
{
    alignas(16) uint64_t _parts[2];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(_parts), value);
    ps2TraceGuestWrite(rdram, vaddr & ~0xFu, 16u, _parts[0], _parts[1], "WRITE128", ctx);
    try
    {
        m_memory.write128(vaddr & ~0xFu, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::kickGifDmaChainFromMMIO(uint8_t *rdram,
                                         R5900Context *ctx,
                                         uint32_t dPcrValue,
                                         uint32_t dStatValue,
                                         uint32_t tadr,
                                         uint32_t chcr)
{
    constexpr uint32_t D_PCR = 0x1000E020u;
    constexpr uint32_t D_STAT = 0x1000E010u;
    constexpr uint32_t GIF_TADR = 0x1000A030u;
    constexpr uint32_t GIF_CHCR = 0x1000A000u;

    ps2TraceGuestWrite(rdram, D_PCR, 4u, dPcrValue, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(D_PCR, dPcrValue);
    ps2TraceGuestWrite(rdram, D_STAT, 4u, dStatValue, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(D_STAT, dStatValue);
    ps2TraceGuestWrite(rdram, GIF_TADR, 4u, tadr, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(GIF_TADR, tadr);
    ps2TraceGuestWrite(rdram, GIF_CHCR, 4u, chcr, 0u, "WRITE32", ctx);
    if (m_memory.tryProcessNativeGifImageUploadChain(m_gs, tadr, chcr))
    {
        if (const ps2x::capture::Hooks *capture = ps2x::capture::g_hooks; capture && capture->odd)
            capture->odd(ps2x::capture::OddNativeGifPath, tadr, chcr);
        drainCompletedDmacHandlers(rdram);
        return;
    }
    if (m_memory.tryProcessNativeGifPackedChain(m_gs, tadr, chcr))
    {
        if (const ps2x::capture::Hooks *capture = ps2x::capture::g_hooks; capture && capture->odd)
            capture->odd(ps2x::capture::OddNativeGifPath, tadr, chcr);
        drainCompletedDmacHandlers(rdram);
        return;
    }
    m_memory.writeIORegister(GIF_CHCR, chcr);
    m_memory.processPendingTransfers();
    drainCompletedDmacHandlers(rdram);
}

void PS2Runtime::requestStop()
{
    m_stopRequested.store(true, std::memory_order_relaxed);
    if (m_eeScheduler)
    {
        m_eeScheduler->requestStop();
    }
}

bool PS2Runtime::isStopRequested() const
{
    return m_stopRequested.load(std::memory_order_relaxed);
}

EeScheduler &PS2Runtime::eeScheduler()
{
    return *m_eeScheduler;
}

const EeScheduler &PS2Runtime::eeScheduler() const
{
    return *m_eeScheduler;
}

void PS2Runtime::postEeEvent(EeEvent event)
{
    m_eeScheduler->postEvent(event);
}

bool PS2Runtime::eeCheckpointDue(uint32_t cycles) noexcept
{
    return m_eeScheduler->checkpointDue(cycles);
}

[[noreturn]] void PS2Runtime::eeWaitVSyncTicks(uint32_t ticks, uint32_t resumePc)
{
    const uint64_t currentTick = m_eeScheduler->currentVSyncTick();
    const uint64_t waitTicks = std::max<uint64_t>(1u, ticks);
    m_eeScheduler->waitVSyncResume(currentTick + waitTicks - 1u, 0, resumePc);
}

void PS2Runtime::addEeExitHandler(int threadId, uint32_t function, uint32_t argument)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    m_eeExitHandlers[threadId].push_back({function, argument});
}

std::vector<PS2Runtime::EeExitHandlerRegistration> PS2Runtime::takeEeExitHandlers(int threadId)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    auto it = m_eeExitHandlers.find(threadId);
    if (it == m_eeExitHandlers.end())
    {
        return {};
    }
    auto handlers = std::move(it->second);
    m_eeExitHandlers.erase(it);
    return handlers;
}

void PS2Runtime::removeEeExitHandlers(int threadId)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    m_eeExitHandlers.erase(threadId);
}

bool PS2Runtime::findEeSyscallOverride(uint32_t syscallNumber, uint32_t &handler) const
{
    const uint32_t presenceIndex = syscallNumber + 256u;
    if (presenceIndex < 512u)
    {
        if ((m_eeSyscallOverridePresence[presenceIndex >> 6u].load(std::memory_order_acquire) & (1ull << (presenceIndex & 63u))) == 0u)
        {
            return false;
        }
    }
    else if (m_eeSyscallOverridesOutOfRange.load(std::memory_order_acquire) == 0u)
    {
        return false;
    }
    std::lock_guard lock(m_eeKernelStateMutex);
    const auto it = m_eeSyscallOverrides.find(syscallNumber);
    if (it == m_eeSyscallOverrides.end())
    {
        return false;
    }
    handler = it->second;
    return true;
}

void PS2Runtime::setEeSyscallOverride(uint8_t *rdram, uint32_t syscallNumber, uint32_t handler)
{
    constexpr uint32_t kTableBase = 0x80011F80u & 0x1FFFFFFFu;
    constexpr uint32_t kMirrorLimit = 0x00080000u;
    const int64_t offset = static_cast<int64_t>(static_cast<int32_t>(syscallNumber)) * 4;
    const int64_t address = static_cast<int64_t>(kTableBase) + offset;

    std::lock_guard lock(m_eeKernelStateMutex);
    if (handler == 0u)
    {
        m_eeSyscallOverrides.erase(syscallNumber);
    }
    else
    {
        m_eeSyscallOverrides[syscallNumber] = handler;
    }
    const uint32_t presenceIndex = syscallNumber + 256u;
    if (presenceIndex < 512u)
    {
        const uint64_t bit = 1ull << (presenceIndex & 63u);
        if (handler == 0u)
            m_eeSyscallOverridePresence[presenceIndex >> 6u].fetch_and(~bit, std::memory_order_acq_rel);
        else
            m_eeSyscallOverridePresence[presenceIndex >> 6u].fetch_or(bit, std::memory_order_acq_rel);
    }
    else
    {
        uint32_t outOfRange = 0u;
        for (const auto &[number, value] : m_eeSyscallOverrides)
        {
            (void)value;
            if (number + 256u >= 512u)
                ++outOfRange;
        }
        m_eeSyscallOverridesOutOfRange.store(outOfRange, std::memory_order_release);
    }
    if (!rdram || address < 0 || address + 4 > kMirrorLimit)
    {
        return;
    }
    const uint32_t guestAddress = static_cast<uint32_t>(address);
    std::memcpy(rdram + guestAddress, &handler, sizeof(handler));
    if (handler == 0u)
    {
        m_eeSyscallMirrorAddresses.erase(guestAddress);
    }
    else
    {
        m_eeSyscallMirrorAddresses.insert(guestAddress);
    }
}

void PS2Runtime::initializeEeKernelState(uint8_t *rdram)
{
    if (!rdram)
    {
        return;
    }
    constexpr uint32_t kTableGuestBase = 0x80011F80u;
    constexpr uint32_t kTableBase = kTableGuestBase & 0x1FFFFFFFu;
    constexpr uint32_t kMirrorLimit = 0x00080000u;
    constexpr uint32_t kProbeBase = 0x000002F0u;

    std::lock_guard lock(m_eeKernelStateMutex);
    for (const uint32_t address : m_eeSyscallMirrorAddresses)
    {
        const uint32_t zero = 0u;
        std::memcpy(rdram + address, &zero, sizeof(zero));
    }
    m_eeSyscallMirrorAddresses.clear();
    const uint32_t high = kTableGuestBase >> 16;
    const uint32_t low = kTableGuestBase & 0xFFFFu;
    std::memcpy(rdram + kProbeBase, &high, sizeof(high));
    std::memcpy(rdram + kProbeBase + 8u, &low, sizeof(low));
    m_eeSyscallMirrorAddresses.insert(kProbeBase);
    m_eeSyscallMirrorAddresses.insert(kProbeBase + 8u);

    for (const auto &[syscallNumber, handler] : m_eeSyscallOverrides)
    {
        const int64_t offset = static_cast<int64_t>(static_cast<int32_t>(syscallNumber)) * 4;
        const int64_t address = static_cast<int64_t>(kTableBase) + offset;
        if (address < 0 || address + 4 > kMirrorLimit)
        {
            continue;
        }
        const uint32_t guestAddress = static_cast<uint32_t>(address);
        std::memcpy(rdram + guestAddress, &handler, sizeof(handler));
        m_eeSyscallMirrorAddresses.insert(guestAddress);
    }
}

void PS2Runtime::HandleIntegerOverflow(R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_INTEGER_OVERFLOW);
}

// PS2X_PRESENT_LOG=<file>: once a second, the window's presentation (presents and new game fields per second, the
// longest gap between presents, swap interval, variable refresh, the monitor's rate), flushed so it can be followed
// while the game runs.
struct PresentLog
{
    using Clock = std::chrono::steady_clock;
    std::FILE *file = nullptr;
    Clock::time_point start = Clock::now(), windowStart = start, last = start;
    uint64_t presents = 0u, firstTick = 0u;
    double longest = 0.0, sum = 0.0;
    bool hadStats = false;
    uint64_t lastShown = 0u, lastSync = 0u, lastDxgiPresents = 0u;
    // RC (Vulkan R1): the host platform's loop (runHostPlatformLoop): its present mode and its longest present.
    const char *hostMode = nullptr;
    double hostPresentMax = 0.0;
    void hostPresent(const char *mode, double ms)
    {
        hostMode = mode;
        hostPresentMax = std::max(hostPresentMax, ms);
    }
    PresentLog()
    {
        if (const char *path = std::getenv("PS2X_PRESENT_LOG"); path && *path)
            if ((file = std::fopen(path, "w")) != nullptr)
                std::fprintf(file, "seconds presents_per_s fields_per_s mean_ms longest_ms swap_interval vrr monitor_hz path present_ms_max "
                                   "shown_per_s refreshes_per_s stale_refreshes dropped composition\n");
    }
    ~PresentLog()
    {
        if (file)
            std::fclose(file);
    }
    void frame(Clock::time_point now, int interval, bool vrr, uint64_t tick)
    {
        if (!file)
            return;
        const double gap = std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        if (presents == 0u)
            firstTick = tick;
        ++presents;
        sum += gap;
        longest = std::max(longest, gap);
        const double span = std::chrono::duration<double>(now - windowStart).count();
        if (span < 1.0)
            return;
        std::fprintf(file, "%.1f %.1f %.1f %.2f %.2f %d %d %d", std::chrono::duration<double>(now - start).count(), presents / span,
                     static_cast<double>(tick - firstTick) / span, sum / static_cast<double>(presents), longest, interval, vrr ? 1 : 0,
                     ps2_host_display::monitorRefreshHz());
        if (hostMode)
        {
            // The host platform (RC_RENDERER=vk): the longest present (the host's present call: the frame's GPU
            // submission and the swapchain's present), and the swapchain's present mode in the composition column.
            std::fprintf(file, " vk %.2f - - - - %s\n", hostPresentMax, hostMode);
            hostPresentMax = 0.0;
        }
        else
#if defined(PS2X_DXGI_PRESENT)
        // DXGI: the longest present (copy + Present), and from the swap chain's frame statistics over this second:
        // pictures that reached the screen, the screen's refreshes, refreshes that showed no new picture (repeats; with
        // variable refresh the screen waits for the next picture, so near 0) and presents never shown (replaced before
        // a refresh). composition: 0 composed by the desktop, 1 overlay, 2 none (independent flip), -1 unknown.
        if (const ps2_dxgi_present::Stats d = ps2_dxgi_present::takeStats(); d.active)
        {
            if (d.statsValid && hadStats && d.shown >= lastShown)
            {
                const double shownDelta = static_cast<double>(d.shown - lastShown);
                const double refreshDelta = static_cast<double>(d.syncRefresh - lastSync);
                const double presentDelta = static_cast<double>(d.presents - lastDxgiPresents);
                std::fprintf(file, " dxgi %.2f %.1f %.1f %.0f %.0f %d\n", d.presentMsMax, shownDelta / span, refreshDelta / span,
                             std::max(0.0, refreshDelta - shownDelta), std::max(0.0, presentDelta - shownDelta), d.composition);
            }
            else
                std::fprintf(file, " dxgi %.2f - - - - %d\n", d.presentMsMax, d.composition);
            hadStats = d.statsValid;
            lastShown = d.shown;
            lastSync = d.syncRefresh;
            lastDxgiPresents = d.presents;
        }
        else
#endif
            std::fprintf(file, " gl - - - - - -\n");
        std::fflush(file);
        windowStart = now;
        presents = 0u;
        sum = longest = 0.0;
    }
};

// RC: the window loops' pacing, shared by the raylib loop in run() and runHostPlatformLoop (Vulkan R1).
// Without V-Sync, present in step with the game's fields: once a field, a set part of the way into it
// (PS2X_PRESENT_PHASE, default 0.5; "off": the fixed-rate cap as before). A window paced by its own clock drifts against
// the game's (59.94 against 60, and both timers' jitter), and whenever the two line up it shows one picture twice and
// skips the next, in bursts of a second or more every few seconds. With variable refresh too (2026-12-08): the screen
// refreshes when a picture arrives, so presenting "as it comes" (polled in 250 us sleeps, which Windows stretches to a
// millisecond or more) gave intervals of 4-13 ms around 8.55 at 117 fps and the screen's rate wandered with them; on
// the field grid they are even. PS2X_VRR_LOCK=0 restores the old wait.
struct PresentPacing
{
    using Clock = std::chrono::steady_clock;
    const double phase = []
    {
        const char *v = std::getenv("PS2X_PRESENT_PHASE");
        if (!v || !*v)
            return 0.5;
        if (std::string_view(v) == "off")
            return -1.0;
        return std::clamp(std::atof(v), 0.0, 0.99);
    }();
    const bool vrrLock = [] { const char *v = std::getenv("PS2X_VRR_LOCK"); return !(v && *v == '0'); }();
    Clock::time_point lockedPresent{};
    uint64_t vrrLastTick = 0u;
    const bool vsyncLock = [] { const char *v = std::getenv("PS2X_VSYNC_LOCK"); return !(v && *v == '0'); }();
    const bool steerLog = std::getenv("PS2X_VSYNC_LOCK_LOG") != nullptr; // each picture: seconds, fields off, interval in us
    Clock::time_point lastTake{};
    double takeInterval = 0.0; // ns between pictures taken, smoothed

    // V-Sync on or adaptive: the presents follow the screen and the fields the game's own clock, and the two drift (120.0
    // against 119.9 Hz). Whenever the moment a picture is taken came to lie where the next one gets ready, one was shown
    // twice and the next skipped, for seconds at a time. So the fields follow the screen: while the screen's rate is the
    // game's and pictures are taken at it (within 1 in 100), each field's start moves by at most 1 in 200 of a field
    // until pictures are taken `phase` into it. Called once a present; the moment is the last one
    // the host noted (a present waits for the card before it takes the picture), else now. PS2X_VSYNC_LOCK=0: off.
    void steer(PS2Runtime &runtime, bool vrr, int swapInterval)
    {
        const auto noted = std::exchange(ps2_host_display::pictureTakenAt, {});
        if (vrr || swapInterval == 0 || phase < 0.0 || !vsyncLock)
            return;
        const auto now = noted != Clock::time_point{} ? noted : Clock::now();
        const double gap = std::chrono::duration<double, std::nano>(now - lastTake).count();
        lastTake = now;
        const double period = std::chrono::duration<double, std::nano>(runtime.eeScheduler().vblankPeriod()).count();
        const int64_t fieldStart = runtime.eeScheduler().fieldStartNanoseconds();
        if (fieldStart == 0 || period <= 0.0)
            return;
        const double screenFields = ps2_host_display::monitorRefreshHz() * period * 1e-9; // (a whole number of Hz)
        if (screenFields < 0.985 || screenFields > 1.015) // 60 or 240 fps on a 120 Hz screen, the original rate, menus
            return;
        if (gap > period * 4.0) // the first one, or the window held up
            return;
        takeInterval = takeInterval > 0.0 ? takeInterval + (gap - takeInterval) / 64.0 : gap;
        if (std::abs(takeInterval - period) > period * 0.01)
            return;
        double off = (static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count() - fieldStart) / period) - phase;
        off -= std::round(off); // how late in the field, in fields: -0.5..0.5
        runtime.eeScheduler().nudgeNextField(static_cast<int64_t>(std::clamp(off * 0.05, -0.005, 0.005) * period));
        if (steerLog)
            std::fprintf(stderr, "[vsync-lock] %.3f %.4f %.1f\n", std::chrono::duration<double>(now.time_since_epoch()).count(), off, takeInterval * 1e-3);
    }

    // Presents on the field grid (V-Sync off, or variable refresh).
    bool lockToFields(bool vrr, int swapInterval) const { return phase >= 0.0 && (vrr ? vrrLock : swapInterval == 0); }
    // The loop's own frame cap (0: none, the loop waits for the game's fields in wait()).
    int cap(bool vrr, int swapInterval, int targetFps) const { return vrr || lockToFields(vrr, swapInterval) ? 0 : targetFps; }

    // Before the frame's picture is taken: wait for the game where the mode asks for it.
    void wait(PS2Runtime &runtime, bool vrr, int swapInterval)
    {
        if (vrr && !lockToFields(vrr, swapInterval))
        {
            // Wait for the game's next vblank (its own rate: 50/60 in menus, the race frame rate in races) instead
            // of presenting at a fixed rate, so a variable-refresh screen follows the game's pictures. A short wait
            // at most, so the window stays responsive while the game is loading.
            const auto waitStart = Clock::now();
            while (runtime.eeScheduler().currentVSyncTick() == vrrLastTick && !runtime.isStopRequested() &&
                   Clock::now() - waitStart < std::chrono::milliseconds(50))
                std::this_thread::sleep_for(std::chrono::microseconds(250));
            vrrLastTick = runtime.eeScheduler().currentVSyncTick();
        }
        else if (lockToFields(vrr, swapInterval))
        {
            const int64_t fieldStart = runtime.eeScheduler().fieldStartNanoseconds();
            const auto period = std::chrono::duration_cast<Clock::duration>(runtime.eeScheduler().vblankPeriod());
            const auto now = Clock::now();
            if (fieldStart != 0 && period.count() > 0)
            {
                auto target = Clock::time_point(std::chrono::duration_cast<Clock::duration>(std::chrono::nanoseconds(fieldStart))) +
                              std::chrono::duration_cast<Clock::duration>(period * phase);
                // One present a field: the first such point at least half a field after the last one.
                const auto earliest = lockedPresent + period / 2;
                if (target < earliest)
                    target += period * ((earliest - target) / period + 1);
                // The game held up (loading) or the grid jumped: wait no longer than a field.
                if (target > now + period * 2)
                    target = now + period;
                // Sleep to a little before, then yield: the system sleep overshoots by up to a millisecond or so.
                if (target - now > std::chrono::milliseconds(2))
                    std::this_thread::sleep_until(target - std::chrono::milliseconds(2));
                while (Clock::now() < target && !runtime.isStopRequested())
                    std::this_thread::yield();
                lockedPresent = target;
            }
        }
    }
};

// PS2X_FRAME_TIMES=<file>: a line per present (both window loops; docs/TESTING.md has the columns).
struct FrameTimesLog
{
    using Clock = std::chrono::steady_clock;
    std::ofstream out;
    Clock::time_point start, lastSwap;
    uint64_t lastSource = 0u, lastHash = 0u;
    uint32_t lastHashWidth = 0u, lastHashHeight = 0u;
    bool hadHash = false, on = false;
    explicit FrameTimesLog(Clock::time_point begin) : start(begin), lastSwap(begin)
    {
        if (const char *path = std::getenv("PS2X_FRAME_TIMES"); path && *path)
        {
            out.open(path);
            if (out)
                out << "seconds,field,source_sequence,render_revision,new_source,interval_ms,submit_ms,swap_ms,shared,hash_valid,image_hash,image_changed,field_phase\n";
            else
                std::cerr << "[gs-present] cannot write frame times: " << path << '\n';
        }
        on = out.is_open() && out.good();
    }
    // source: the picture's number; knownSource: new_source is meaningful (else -1); shared: the column's value.
    void write(PS2Runtime &runtime, Clock::time_point submitStart, Clock::time_point swapStart, const GSSharedPresent::Frame &frame,
               uint64_t source, bool knownSource, int shared)
    {
        const auto now = Clock::now();
        const uint64_t field = runtime.eeScheduler().currentVSyncTick();
        out << std::chrono::duration<double>(now - start).count() << ',' << field << ','
            << source << ',' << frame.renderSequence << ','
            << (knownSource ? static_cast<int>(source != 0u && source != lastSource) : -1) << ','
            << std::chrono::duration<double, std::milli>(now - lastSwap).count() << ','
            << std::chrono::duration<double, std::milli>(swapStart - submitStart).count() << ','
            << std::chrono::duration<double, std::milli>(now - swapStart).count() << ',' << shared;
        const bool imageChanged = frame.hashValid && (!hadHash || frame.contentHash != lastHash ||
                                  frame.width != lastHashWidth || frame.height != lastHashHeight);
        out << ',' << frame.hashValid << ',' << frame.contentHash << ','
            << (frame.hashValid ? static_cast<int>(imageChanged) : -1) << ','
            << [&]
            {
                // where in the game's field the picture was taken (0: its start; see PresentPacing)
                const int64_t fieldStart = runtime.eeScheduler().fieldStartNanoseconds();
                const double period = std::chrono::duration<double, std::nano>(runtime.eeScheduler().vblankPeriod()).count();
                if (fieldStart == 0 || period <= 0.0)
                    return -1.0;
                const auto taken = std::chrono::duration_cast<std::chrono::nanoseconds>(submitStart.time_since_epoch()).count();
                return static_cast<double>(taken - fieldStart) / period;
            }() << '\n';
        hadHash = frame.hashValid;
        lastHash = frame.contentHash;
        lastHashWidth = frame.width;
        lastHashHeight = frame.height;
        lastSource = source;
        lastSwap = now;
    }
};

// RC (GitHub issue 1, 2026-12-11): the display and the system kept awake while the game runs, in either host loop
// (both run on run()'s thread, which outlives the game thread): a game is driven by a gamepad, whose input does not
// reset Windows' idle timer, so the screensaver or display sleep came on mid-race. SetThreadExecutionState holds the
// state for the calling thread until it is changed or the thread ends (an abnormal exit clears it too). Released
// while the window is minimised (nobody is watching; the user's own power settings apply again) and on the loop's
// exit; not at all in a headless run. Game-neutral.
#if defined(_WIN32)
extern "C" __declspec(dllimport) unsigned long __stdcall SetThreadExecutionState(unsigned long flags);
#endif
static void keepDisplayAwake(bool awake)
{
#if defined(_WIN32)
    static int current = -1; // run()'s thread only
    const int want = awake && !ps2_host_display::headless ? 1 : 0;
    if (want == current)
        return;
    constexpr unsigned long kContinuous = 0x80000000ul, kSystemRequired = 0x1ul, kDisplayRequired = 0x2ul;
    // The thread's previous state, 0 on failure.
    const unsigned long previous = SetThreadExecutionState(want ? kContinuous | kSystemRequired | kDisplayRequired : kContinuous);
    std::cerr << "[power] display and system " << (want ? "kept awake" : "released") << " (previous state 0x" << std::hex
              << previous << std::dec << (previous ? ")" : ", failed)") << std::endl;
    current = want;
#else
    (void)awake;
#endif
}

// RC (renderer plan P0 step 3; Vulkan R1, 2026-12-08): the host loop with a host platform (ps2_host_platform.h) in
// place of raylib's window. The same steps and pacing as the raylib loop in run(): V-Sync / adaptive / variable refresh
// from the settings handed to the host's present mode, the frame cap at the frame-rate setting (hostTargetFps) with
// V-Sync on or adaptive, the field grid (PresentPacing) with V-Sync off or variable refresh, the monitor's rate for the
// variable-refresh cap, fullscreen from the settings and F11, PS2X_PRESENT_LOG and PS2X_FRAME_TIMES, "shot <name>";
// then poll events, sample input, the F5/F9/F10 keys. The game itself is paced by the EeScheduler as before. Not here:
// the debug panel, the performance overlay's drawing (F3) and the save-state message; PS2X_SCREENSHOT_FIELDS
// screenshots are the GS picture at its own size rather than the window.
static void runHostPlatformLoop(PS2Runtime &runtime, const ps2_host_platform::Hooks &platform,
                                const std::atomic<bool> &gameThreadFinished, std::vector<uint64_t> &screenshotFields,
                                bool hashImages, PresentPacing &pacing, PresentLog &presentLog, FrameTimesLog &frameTimes)
{
    using Clock = std::chrono::steady_clock;
    auto previous = Clock::now();
    auto lastPresent = previous;
    uint64_t presentedSequence = 0u, presentCount = 0u;
    int swapInterval = 0, appliedCap = -1;
    bool appliedVrr = false, modeKnown = false;
    while (!runtime.isStopRequested() && !gameThreadFinished.load(std::memory_order_acquire))
    {
        keepDisplayAwake(!platform.minimized()); // RC (GitHub issue 1)
        if (platform.minimized())
        {
            if (!platform.pumpEvents() || ps2_host_input::liveQuit() || ps2_host_display::quitRequested())
            {
                runtime.requestStop();
                break;
            }
            ps2_host_input::sample();
            platform.present(nullptr, 0u, 0u, ps2_host_display::aspect()); // shows nothing: takes the game's pictures as they come
            std::this_thread::sleep_for(std::chrono::duration<double>(1.0 / 120.0)); // raylib loop: WaitTime(1.0 / 120.0)
            previous = lastPresent = Clock::now();
            continue;
        }
        ps2_host_display::updateWindowAspect();
        // V-Sync, variable refresh and the frame cap (Game Options > Display, PS2X_VSYNC, PS2X_VRR, the frame rate).
        const bool vrr = ps2_host_display::variableRefresh.load(std::memory_order_acquire);
        {
            const int interval = ps2_host_display::swapIntervalRequest.exchange(0x7fff, std::memory_order_acq_rel);
            if (interval != 0x7fff)
                swapInterval = interval;
            if (interval != 0x7fff || vrr != appliedVrr || !modeKnown)
            {
                if (platform.setPresentMode)
                    platform.setPresentMode(swapInterval, vrr);
                appliedVrr = vrr;
                modeKnown = true;
                std::cerr << "[present] swap interval " << swapInterval << ", variable refresh " << (vrr ? 1 : 0) << " (host: "
                          << (platform.presentModeName ? platform.presentModeName() : "?") << ")" << std::endl;
            }
        }
        if (const int fps = ps2_host_display::targetFpsRequest.exchange(0, std::memory_order_acq_rel); fps > 0)
            ps2_host_display::hostTargetFps = fps;
        const int cap = pacing.cap(vrr, swapInterval, ps2_host_display::hostTargetFps);
        if (cap != appliedCap)
        {
            appliedCap = cap;
            std::cerr << "[present] " << (vrr ? "variable refresh: each new picture presented as it comes" : cap ? "fixed rate, cap " : "field grid")
                      << (vrr || !cap ? "" : std::to_string(cap)) << std::endl;
        }
        if ((presentCount++ & 63u) == 0u && platform.monitorRefreshHz)
            ps2_host_display::monitorHz.store(platform.monitorRefreshHz(), std::memory_order_release);
        pacing.wait(runtime, vrr, swapInterval);
        pacing.steer(runtime, vrr, swapInterval);
        presentLog.frame(Clock::now(), swapInterval, vrr, runtime.eeScheduler().currentVSyncTick());

        const auto submitStart = Clock::now();
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSSharedPresent::Frame frame;
        const std::vector<uint8_t> *pixels = nullptr;
        bool fresh = false;
        // RC_VK_GS_PICTURE=always: read the emulated GS picture back every frame even when it is not shown (as before).
        static const bool alwaysPicture = [] { const char *v = std::getenv("RC_VK_GS_PICTURE"); return v && std::string_view(v) == "always"; }();
        const bool shotSoon = !screenshotFields.empty() && runtime.eeScheduler().currentVSyncTick() + 2u >= screenshotFields.back();
        const bool wantPicture = alwaysPicture || !platform.wantsGsPicture || platform.wantsGsPicture() || shotSoon || hashImages;
        UploadFrame(nullptr, &runtime, width, height, hashImages, frame, &pixels, &fresh, wantPicture);
        const bool havePicture = pixels && width != 0u && height != 0u && pixels->size() >= static_cast<size_t>(width) * height * 4u;
        // PS2X_PAD_LIVE "shot <name>": the window as presented.
        std::string shotPath;
        if (std::string shotName; ps2_host_input::takeScreenshotRequest(shotName))
        {
            const char *directory = std::getenv("PS2X_SCREENSHOT_DIR");
            shotPath = (std::filesystem::path(directory && *directory ? directory : ".") / (shotName + ".png")).string();
            if (platform.requestCapture)
                platform.requestCapture();
        }
        const auto swapStart = Clock::now();
        {
            const ps2x::hitch::Stage stage("window: draw and present");
            platform.present(havePicture && fresh ? pixels->data() : nullptr, havePicture ? width : 0u, havePicture ? height : 0u,
                             ps2_host_display::aspect());
        }
        const auto presented = Clock::now();
        presentLog.hostPresent(platform.presentModeName ? platform.presentModeName() : "?",
                               std::chrono::duration<double, std::milli>(presented - swapStart).count());
        if (!shotPath.empty())
        {
            std::vector<uint8_t> rgba;
            int shotWidth = 0, shotHeight = 0;
            if (platform.takeCapture && platform.takeCapture(rgba, shotWidth, shotHeight))
            {
                Image image{rgba.data(), shotWidth, shotHeight, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                ExportImage(image, shotPath.c_str());
            }
            else
                std::cerr << "[present] screenshot " << shotPath << ": the host gave no picture" << std::endl;
        }
        if (!screenshotFields.empty() && runtime.eeScheduler().currentVSyncTick() >= screenshotFields.back())
        {
            const char *directory = std::getenv("PS2X_SCREENSHOT_DIR");
            if (directory && havePicture)
            {
                const auto path = std::filesystem::path(directory) / ("field-" + std::to_string(runtime.eeScheduler().currentVSyncTick()) + ".png");
                Image image{const_cast<uint8_t *>(pixels->data()), static_cast<int>(width), static_cast<int>(height), 1,
                            PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                ExportImage(image, path.string().c_str());
            }
            screenshotFields.pop_back();
        }
        // The picture's number: the host's (the native picture's display cycle) or the emulated GS picture's sequence.
        const uint64_t hostSequence = platform.pictureSequence ? platform.pictureSequence() : 0u;
        const uint64_t source = hostSequence ? hostSequence : frame.sequence;
        {
            presentedSequence = std::max(presentedSequence, source);
            ps2x::perfoverlay::recordPresent(std::chrono::duration<double>(presented - lastPresent).count(),
                                             runtime.eeScheduler().currentVSyncTick(), false, presentedSequence);
            lastPresent = presented;
        }
        if (frameTimes.on)
            frameTimes.write(runtime, submitStart, swapStart, frame, source, true, 0);
        // EndDrawing's frame time control (raylib's SetTargetFPS): wait out the rest of 1/cap s since the last frame ended.
        auto now = Clock::now();
        if (cap > 0)
        {
            const auto target = previous + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / cap));
            if (target - now > std::chrono::milliseconds(2))
                std::this_thread::sleep_until(target - std::chrono::milliseconds(2));
            while (Clock::now() < target && !runtime.isStopRequested())
                std::this_thread::yield();
            now = Clock::now();
        }
        ps2_host_platform::g_frameSeconds.store(std::chrono::duration<float>(now - previous).count(), std::memory_order_relaxed);
        previous = now;
        const bool open = [&]
        {
            const ps2x::hitch::Stage stage("window: events");
            return platform.pumpEvents();
        }();
        // The screen mode: requested by the settings (Game Options > Display, PS2X_FULLSCREEN) or F11.
        if (const int want = ps2_host_display::takeScreenMode(platform.fullscreen && platform.fullscreen(),
                                                              ps2_host_input::windowKeyPressed(KEY_F11)); // the keyboard, or a PS2X_PAD_LIVE "key F11" line
            want >= 0)
        {
            ps2_host_input::releaseMouse();
            platform.setScreenMode(want);
        }
        ps2_host_input::sample();
#if PS2X_SAVE_STATES
        if (platform.keyPressed(KEY_F5))
            ps2x::savestate::requestQuickSave();
        if (platform.keyPressed(KEY_F9))
            ps2x::savestate::requestQuickLoad();
#endif
        if (const ps2x::capture::Hooks *hooks = ps2x::capture::g_hooks; hooks && hooks->hotkey && platform.keyPressed(KEY_F10))
            hooks->hotkey(); // RC frame record (batch 4)
        if (!open || ps2_host_input::liveQuit() || ps2_host_display::quitRequested())
        {
            RUNTIME_LOG("[run] window close requested, breaking out of loop");
            runtime.requestStop();
            break;
        }
    }
}

void PS2Runtime::run()
{
    m_stopRequested.store(false, std::memory_order_relaxed);
    ps2_stubs::resetSifState();
    resetIop();
    ps2_stubs::resetAudioStubState();
    ps2_stubs::resetMpegStubState();
    initializeEeKernelState(m_memory.getRDRAM());
    m_cpuContext.r[4] = _mm_setzero_si128();
    m_cpuContext.r[5] = _mm_setzero_si128();
    m_cpuContext.r[29] = _mm_set_epi64x(0, static_cast<int64_t>(PS2_RAM_SIZE - 0x10u));
    m_debugPc.store(m_cpuContext.pc, std::memory_order_relaxed);
    m_debugRa.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[31], 0)), std::memory_order_relaxed);
    m_debugSp.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[29], 0)), std::memory_order_relaxed);
    m_debugGp.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[28], 0)), std::memory_order_relaxed);

    RUNTIME_LOG("Starting execution at address 0x" << std::hex << m_cpuContext.pc << std::dec);

    Texture2D frameTex{};
    ps2_host_display::updateWindowAspect();
    if (!ps2_host_platform::hooks())
        ps2_host_display::publishWindowLayout(); // RC: the renderer's first targets at the window's size

    std::atomic<bool> gameThreadFinished{false};
    ps2_host_input::setFieldCounter(&m_memory.gs().vsyncTick);
    ps2_io_trace::setFieldCounter(&m_memory.gs().vsyncTick); // RC: RC_PAD_TRACE, RC_CARD_TRACE
    ps2_host_input::sample();

    std::thread gameThread([&]()
                           {
        ThreadNaming::SetCurrentThreadName("GameThread");
        ThreadPriority::RaiseCurrentThread(ThreadPriority::Level::Highest);
        try
        {
            m_eeScheduler->reset(m_memory.getRDRAM(), m_cpuContext);
            m_eeScheduler->run();
            uint32_t pc = m_debugPc.load(std::memory_order_relaxed);
            RUNTIME_LOG("Game thread returned. PC=0x" << std::hex << pc
                      << " RA=0x" << static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[31], 0)) << std::dec << std::endl);
        }
        catch (const std::exception &e)
        {
            std::cerr << "Error during program execution: " << e.what() << std::endl;
            ps2_host_display::fail(ps2_host_display::ExitError);
        }
        catch (...)
        {
            std::cerr << "Error during program execution: unknown exception" << std::endl;
            ps2_host_display::fail(ps2_host_display::ExitError);
        }
        gameThreadFinished.store(true, std::memory_order_release); });

    ThreadPriority::RaiseCurrentThread(ThreadPriority::Level::AboveNormal);
    bool restoreMaximized = false;
    uint64_t tick = 0;
    using PresentClock = std::chrono::steady_clock;
    const auto presentStart = PresentClock::now();
    FrameTimesLog frameTimes(presentStart); // PS2X_FRAME_TIMES
    auto lastPresent = presentStart;
    uint64_t presentedSequence = 0u;
    if (const char *overlay = std::getenv("PS2X_PERF_OVERLAY"); overlay && *overlay == '1')
        ps2x::perfoverlay::setVisible(true);
    const bool tracingFrames = frameTimes.on;
    std::vector<uint64_t> screenshotFields;
    if (const char *fields = std::getenv("PS2X_SCREENSHOT_FIELDS"))
    {
        std::istringstream input(fields);
        std::string value;
        while (std::getline(input, value, ','))
            screenshotFields.push_back(std::strtoull(value.c_str(), nullptr, 10));
        std::sort(screenshotFields.rbegin(), screenshotFields.rend());
    }
    const char *hashSetting = std::getenv("PS2X_FRAME_HASH");
    const bool hashImages = hashSetting && *hashSetting == '1';
    int swapInterval = 0, requestedInterval = 0, appliedCap = ps2_host_display::hostTargetFps;
    uint64_t presentCount = 0u;
    PresentLog presentLog;
    PresentPacing pacing; // PS2X_PRESENT_PHASE, PS2X_VRR_LOCK
    const ps2_host_platform::Hooks *platform = ps2_host_platform::hooks();
    if (platform)
        runHostPlatformLoop(*this, *platform, gameThreadFinished, screenshotFields, hashImages, pacing, presentLog, frameTimes);
    while (!platform && !isStopRequested() && !gameThreadFinished.load(std::memory_order_acquire))
    {
        keepDisplayAwake(!IsWindowMinimized()); // RC (GitHub issue 1)
        if (IsWindowMinimized())
        {
            PollInputEvents();
            ps2_host_input::sample();
            if (WindowShouldClose() || ps2_host_input::liveQuit() || ps2_host_display::quitRequested())
            {
                requestStop();
                break;
            }
            WaitTime(1.0 / 120.0);
            lastPresent = PresentClock::now();
            continue;
        }
        PS2_IF_AGRESSIVE_LOGS({
            tick++;
            if ((tick % 120) == 0)
            {
                uint64_t curDma = m_memory.dmaStartCount();
                uint64_t curGif = m_memory.gifCopyCount();
                uint64_t curGs = m_memory.gsWriteCount();
                uint64_t curVif = m_memory.vifWriteCount();
                const GSRegisters &gs = m_memory.gs();
                const uint32_t dbgPc = m_debugPc.load(std::memory_order_relaxed);
                const uint32_t dbgRa = m_debugRa.load(std::memory_order_relaxed);
                const uint32_t dbgSp = m_debugSp.load(std::memory_order_relaxed);
                const uint32_t dbgGp = m_debugGp.load(std::memory_order_relaxed);
                const auto eeSnapshot = m_eeScheduler->snapshot();

                RUNTIME_LOG("[run:tick] tick=" << tick
                                               << " pc=0x" << std::hex << dbgPc
                                               << " ra=0x" << dbgRa
                                               << " sp=0x" << dbgSp
                                               << " gp=0x" << dbgGp
                                               << " dispfb1=0x" << gs.dispfb1
                                               << " display1=0x" << gs.display1
                                               << std::dec
                                               << " activeThreads=" << eeSnapshot.threads.size()
                                               << " dma=" << curDma
                                               << " gif=" << curGif
                                               << " gsw=" << curGs
                                               << " vif=" << curVif
                                               << std::endl);

            }
        });
        ps2_host_display::updateWindowAspect();
#if !defined(PLATFORM_VITA)
        // V-Sync, variable refresh and the frame cap (Game Options > Enhancements, PS2X_VSYNC, PS2X_VRR).
        {
            const int interval = ps2_host_display::swapIntervalRequest.exchange(0x7fff, std::memory_order_acq_rel);
            if (interval != 0x7fff)
            {
                // GL's interval is set either way (DXGI may hand the window back to OpenGL mid-run).
                const int applied = applySwapInterval(interval);
                requestedInterval = interval;
#if defined(PS2X_DXGI_PRESENT)
                if (ps2_dxgi_present::active())
                {
                    swapInterval = interval; // DXGI does adaptive itself (ps2_dxgi_present.cpp)
                    std::cerr << "[present] swap interval " << interval << " (DXGI)" << std::endl;
                }
                else
#endif
                {
                    swapInterval = applied;
                    std::cerr << "[present] swap interval " << applied << (interval < 0 && applied > 0 ? " (adaptive not supported)" : "") << std::endl;
                }
            }
            if (const int fps = ps2_host_display::targetFpsRequest.exchange(0, std::memory_order_acq_rel); fps > 0)
                ps2_host_display::hostTargetFps = fps;
            const bool vrr = ps2_host_display::variableRefresh.load(std::memory_order_acquire);
            // RC: without V-Sync or with variable refresh, present in step with the game's fields (PresentPacing).
            const int cap = pacing.cap(vrr, swapInterval, ps2_host_display::hostTargetFps);
            if (cap != appliedCap)
            {
                SetTargetFPS(cap);
                appliedCap = cap;
                std::cerr << "[present] " << (vrr ? "variable refresh: each new picture presented as it comes" : "fixed rate, cap ") << (vrr ? "" : std::to_string(cap)) << std::endl;
            }
            if ((presentCount++ & 63u) == 0u)
                ps2_host_display::monitorHz.store(GetMonitorRefreshRate(GetCurrentMonitor()), std::memory_order_release);
            pacing.wait(*this, vrr, swapInterval);
            pacing.steer(*this, vrr, swapInterval);
#if defined(PS2X_DXGI_PRESENT)
            ps2_dxgi_present::setMode(requestedInterval, vrr, ps2_host_display::monitorRefreshHz());
#endif
            presentLog.frame(PresentClock::now(), swapInterval, vrr, eeScheduler().currentVSyncTick());
        }
#endif
        const auto submitStart = tracingFrames ? PresentClock::now() : presentStart;
        uint32_t presentWidth = 0u;
        uint32_t presentHeight = 0u;
        GSSharedPresent::Frame sharedFrame;
        UploadFrame(&frameTex, this, presentWidth, presentHeight, hashImages, sharedFrame);
        Texture2D displayTex = frameTex;
        const bool shared = GSSharedPresent::Active();
        if (shared)
        {
            sharedFrame = {};
            displayTex = {};
            presentWidth = presentHeight = 0u;
            if (GSSharedPresent::Acquire(sharedFrame))
            {
                displayTex = Texture2D{sharedFrame.texture, static_cast<int>(sharedFrame.width),
                                       static_cast<int>(sharedFrame.height), 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                presentWidth = sharedFrame.width;
                presentHeight = sharedFrame.height;
            }
        }
        else
        {
            sharedFrame.width = presentWidth;
            sharedFrame.height = presentHeight;
        }

        BeginDrawing();
        ClearBackground(BLACK);
        if (displayTex.id != 0 && presentWidth != 0u && presentHeight != 0u)
        {
            // RC: the picture's place in whole pixels (layoutPicture). A picture composed at the size asked for
            // (renderRequest: window-based render resolution) is shown one to one, its overscan crop in whole pixels;
            // any other (a movie, a frame from before a resize, a fixed PS2X_GS_HW_SCALE) is scaled as before.
            const ps2_host_display::PictureLayout layout = ps2_host_display::publishWindowLayout();
            Rectangle srcRect{0.0f, 0.0f, 0.0f, 0.0f};
            if (presentWidth == static_cast<uint32_t>(layout.fullWidth) && presentHeight == static_cast<uint32_t>(layout.fullHeight))
                srcRect = Rectangle{static_cast<float>(layout.cropX), static_cast<float>(layout.cropY),
                                    static_cast<float>(layout.showWidth), static_cast<float>(layout.showHeight)};
            else
            {
                // The game's unpainted border, cropped as the game asks (setOverscanCrop): the same fraction from each edge.
                const float crop = ps2_host_display::overscanCrop.load(std::memory_order_relaxed);
                const float w = static_cast<float>(presentWidth), h = static_cast<float>(presentHeight);
                const float cropY = ps2_host_display::overscanCropFractionY();
                srcRect = Rectangle{w * crop, h * cropY, w * (1.0f - 2.0f * crop), h * (1.0f - 2.0f * cropY)};
            }
            const Rectangle dstRect{layout.x, layout.y, layout.width, layout.height};
            DrawTexturePro(displayTex, srcRect, dstRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        }
        else
            ps2_host_display::publishWindowLayout();
        if (m_debugUiInitialized && m_debugUiDrawCallback)
        {
            m_debugUiDrawCallback(*this, m_debugUiUserData);
        }
        ps2x::perfoverlay::draw();
#if PS2X_SAVE_STATES
        {
            std::string stateText;
            float stateAlpha = 0.0f;
            if (ps2x::savestate::overlayMessage(stateText, stateAlpha))
            {
                const int fontSize = std::max(18, GetScreenHeight() / 30);
                const int width = MeasureText(stateText.c_str(), fontSize);
                DrawRectangle(12, 12, width + 24, fontSize + 16, Fade(BLACK, 0.6f * stateAlpha));
                DrawText(stateText.c_str(), 24, 20, fontSize, Fade(RAYWHITE, stateAlpha));
            }
        }
#endif
        if (!screenshotFields.empty() && eeScheduler().currentVSyncTick() >= screenshotFields.back())
        {
            if (const char *directory = std::getenv("PS2X_SCREENSHOT_DIR"))
            {
                const auto path = std::filesystem::path(directory) / ("field-" + std::to_string(eeScheduler().currentVSyncTick()) + ".png");
                rlDrawRenderBatchActive();
                const Image screen = LoadImageFromScreen();
                ExportImage(screen, path.string().c_str());
                UnloadImage(screen);
            }
            screenshotFields.pop_back();
        }
        std::string dxgiShotName;
        if (std::string shotName; ps2_host_input::takeScreenshotRequest(shotName)) // PS2X_PAD_LIVE "shot <name>"
        {
            const char *directory = std::getenv("PS2X_SCREENSHOT_DIR");
            const auto path = std::filesystem::path(directory && *directory ? directory : ".") / (shotName + ".png");
            rlDrawRenderBatchActive();
            const Image screen = LoadImageFromScreen();
            ExportImage(screen, path.string().c_str());
            UnloadImage(screen);
#if defined(PS2X_DXGI_PRESENT)
            // With DXGI presenting, also what the swap chain was given (<name>.dxgi.png): the copy's orientation and colours.
            if (ps2_dxgi_present::active())
            {
                ps2_dxgi_present::requestCapture();
                dxgiShotName = (std::filesystem::path(directory && *directory ? directory : ".") / (shotName + ".dxgi.png")).string();
            }
#endif
        }
#if defined(PS2X_HAS_WATCH_RECT)
        // Test aid: PS2X_WATCH_RECT=<x0>,<y0>,<x1>,<y1> (fractions of the window) with PS2X_WATCH_LOG=<file> writes,
        // for every present, its number, the game's field, the picture's sequence and the rectangle's mean red, green
        // and blue: a one-picture flash in a small part of the screen can then be counted without anyone watching.
        // A present whose mean differs from the one before by PS2X_WATCH_JUMP (default 25, on any channel) also saves
        // the window as watch-<present>.png in PS2X_SCREENSHOT_DIR (at most PS2X_WATCH_SHOTS, default 40).
        {
            static const char *const watchSpec = std::getenv("PS2X_WATCH_RECT");
            static float watchRect[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            static std::ofstream watchLog;
            static bool watchReady = false, watchOn = false;
            static double watchLast[3] = {-1.0, -1.0, -1.0};
            static uint64_t watchPresent = 0u;
            static int watchShots = 40;
            static double watchJump = 25.0;
            if (!watchReady)
            {
                watchReady = true;
                const char *logPath = std::getenv("PS2X_WATCH_LOG");
                if (watchSpec && logPath &&
                    std::sscanf(watchSpec, "%f,%f,%f,%f", &watchRect[0], &watchRect[1], &watchRect[2], &watchRect[3]) == 4)
                {
                    watchLog.open(logPath, std::ios::out | std::ios::trunc | std::ios::binary);
                    watchOn = watchLog.is_open();
                    if (const char *value = std::getenv("PS2X_WATCH_JUMP"))
                        watchJump = std::atof(value);
                    if (const char *value = std::getenv("PS2X_WATCH_SHOTS"))
                        watchShots = std::atoi(value);
                }
            }
            if (watchOn)
            {
                rlDrawRenderBatchActive();
                const int sw = GetRenderWidth(), sh = GetRenderHeight();
                const int x0 = std::clamp(static_cast<int>(watchRect[0] * sw), 0, sw - 1), x1 = std::clamp(static_cast<int>(watchRect[2] * sw), x0 + 1, sw);
                const int y0 = std::clamp(static_cast<int>(watchRect[1] * sh), 0, sh - 1), y1 = std::clamp(static_cast<int>(watchRect[3] * sh), y0 + 1, sh);
                static std::vector<uint8_t> pixels;
                pixels.resize(static_cast<size_t>(x1 - x0) * static_cast<size_t>(y1 - y0) * 4u);
                glReadPixels(x0, sh - y1, x1 - x0, y1 - y0, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, pixels.data());
                double sum[3] = {0.0, 0.0, 0.0};
                for (size_t i = 0; i < pixels.size(); i += 4u)
                    for (int c = 0; c < 3; ++c)
                        sum[c] += pixels[i + static_cast<size_t>(c)];
                bool jump = false;
                for (int c = 0; c < 3; ++c)
                {
                    sum[c] /= static_cast<double>(pixels.size() / 4u);
                    jump = jump || (watchLast[c] >= 0.0 && std::abs(sum[c] - watchLast[c]) >= watchJump);
                    watchLast[c] = sum[c];
                }
                char line[160];
                std::snprintf(line, sizeof line, "%llu %llu %llu %.1f %.1f %.1f%s\n", static_cast<unsigned long long>(watchPresent),
                              static_cast<unsigned long long>(eeScheduler().currentVSyncTick()),
                              static_cast<unsigned long long>(sharedFrame.sequence), sum[0], sum[1], sum[2], jump ? " jump" : "");
                watchLog << line;
                if (jump && watchShots > 0)
                {
                    --watchShots;
                    watchLog.flush();
                    const char *directory = std::getenv("PS2X_SCREENSHOT_DIR");
                    const auto path = std::filesystem::path(directory && *directory ? directory : ".") / ("watch-" + std::to_string(watchPresent) + ".png");
                    const Image screen = LoadImageFromScreen();
                    ExportImage(screen, path.string().c_str());
                    UnloadImage(screen);
                }
                ++watchPresent;
            }
        }
#endif
        const auto swapStart = tracingFrames ? PresentClock::now() : presentStart;
        EndDrawing();
#if defined(PS2X_DXGI_PRESENT)
        if (!dxgiShotName.empty())
        {
            std::vector<uint8_t> pixels;
            int width = 0, height = 0;
            if (ps2_dxgi_present::takeCapture(pixels, width, height))
            {
                Image image{pixels.data(), width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                ExportImage(image, dxgiShotName.c_str());
            }
        }
#endif
        {
            const auto presented = PresentClock::now();
            presentedSequence = std::max(presentedSequence, sharedFrame.sequence);
            ps2x::perfoverlay::recordPresent(std::chrono::duration<double>(presented - lastPresent).count(),
                                             eeScheduler().currentVSyncTick(), shared, presentedSequence);
            lastPresent = presented;
        }
        if (tracingFrames)
            frameTimes.write(*this, submitStart, swapStart, sharedFrame, shared ? sharedFrame.sequence : eeScheduler().currentVSyncTick(),
                             shared, shared ? 1 : 0);
#if !defined(PLATFORM_VITA)
        // The screen mode: requested by the settings (Game Options > Display, PS2X_FULLSCREEN) or F11.
        {
            static int current = ps2_host_display::ScreenWindow;
            const int want = ps2_host_display::takeScreenMode(current != ps2_host_display::ScreenWindow, IsKeyPressed(KEY_F11));
            if (want >= 0)
                current = setRaylibScreenMode(current, want, restoreMaximized);
        }
#endif
        {
            // The mouse pointer is put away once the mouse has rested for two seconds over a game that has the keyboard, and
            // is back with the first motion or click (platform/vk_host.cpp's restCursor). Not while it is captured: raylib
            // has hidden it then. Before the input's sample, whose click may capture it.
            static bool rested = false;
            static double movedAt = GetTime();
            const Vector2 moved = GetMouseDelta();
            if (moved.x != 0.0f || moved.y != 0.0f || IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT))
                movedAt = GetTime();
            const bool rest = GetTime() - movedAt > 2.0 && IsWindowFocused();
            if (rest && !rested && !IsCursorHidden())
            {
                HideCursor();
                rested = true;
            }
            else if (!rest && rested)
            {
                ShowCursor();
                rested = false;
            }
        }
        ps2_host_input::sample();
        if (IsKeyPressed(KEY_F3))
            ps2x::perfoverlay::toggle();
#if PS2X_SAVE_STATES
        if (IsKeyPressed(KEY_F5))
            ps2x::savestate::requestQuickSave();
        if (IsKeyPressed(KEY_F9))
            ps2x::savestate::requestQuickLoad();
#endif
        if (const ps2x::capture::Hooks *hooks = ps2x::capture::g_hooks; hooks && hooks->hotkey && IsKeyPressed(KEY_F10))
            hooks->hotkey(); // RC frame record (batch 4)

        if (WindowShouldClose() || ps2_host_input::liveQuit() || ps2_host_display::quitRequested())
        {
            RUNTIME_LOG("[run] window close requested, breaking out of loop");
            requestStop();
            break;
        }
    }

    requestStop();
    if (gameThread.joinable())
    {
        gameThread.join();
    }
    // RC: the IOP's exit report (PADS_CARD_DESIGN batch PC1): instructions per field, SIO2 counters, modules, threads.
    if (m_iopSubsystem)
    {
        for (const std::string &line : m_iopSubsystem->statsReport(m_memory.gs().vsyncTick.load()))
            std::fprintf(stderr, "[iop-stats] %s\n", line.c_str());
        std::fflush(stderr);
    }

    if (m_debugUiInitialized && m_debugUiShutdownCallback)
    {
        m_debugUiShutdownCallback(*this, m_debugUiUserData);
        m_debugUiInitialized = false;
    }
    if (frameTex.id != 0)
        UnloadTexture(frameTex);
    GSSharedPresent::ShutdownHost();
    ps2_host_input::releaseMouse();
    ps2_host_gamepad::shutdown(); // a Steam Controller's lizard mode back on before the window (and SDL) goes
#if defined(PS2X_DXGI_PRESENT)
    ps2_dxgi_present::shutdown();
#endif
    if (platform)
        platform->close();
    else
        CloseWindow();
    keepDisplayAwake(false); // RC (GitHub issue 1)

    RUNTIME_LOG("[run] exiting loop");
}
