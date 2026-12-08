// Windows only: the window's icon (title bar, taskbar, Alt+Tab) from icon.ico, the memory card icon the game draws from
// the player's disc (decomp/rc_save_icon.h). Without the file (the first run, before the front end has loaded) the
// window keeps the executable's plain icon.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <thread>

#include "../decomp/rc_save_icon.h"

namespace {

struct Found
{
    DWORD process;
    HWND window;
};

// The process's visible top-level window (the game opens one).
HWND gameWindow()
{
    Found found = {GetCurrentProcessId(), nullptr};
    EnumWindows(
        [](HWND w, LPARAM p) -> BOOL {
            auto *f = reinterpret_cast<Found *>(p);
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            if (pid != f->process || !IsWindowVisible(w) || GetWindow(w, GW_OWNER) != nullptr)
                return TRUE;
            f->window = w;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&found));
    return found.window;
}

// Posted, not sent: the window's thread may be waiting on the caller's. The icons stay loaded for the process's life.
bool apply(const char *path)
{
    const HWND window = gameWindow();
    if (!window)
        return false;
    const auto load = [path](int w, int h) {
        return static_cast<HICON>(LoadImageA(nullptr, path, IMAGE_ICON, w, h, LR_LOADFROMFILE));
    };
    const HICON big = load(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    const HICON small = load(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    if (big)
        PostMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
    if (small)
        PostMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small));
    // Which window got it (GLFW's "GLFW30" or SDL's "SDL_app" with RC_RENDERER=vk), the first time.
    static bool logged = false;
    if (!logged && (big || small))
    {
        logged = true;
        char cls[64] = {};
        GetClassNameA(window, cls, sizeof cls);
        std::fprintf(stderr, "[icon] window icon set (%s window)\n", cls);
    }
    return true; // the window is there; no icon file is fine
}

// At start: the icon a previous run wrote, as soon as the window is open (up to a minute; a window that is not open by
// then gets the icon when the front end loads).
__attribute__((constructor(102))) void install()
{
    rc::saveIcon::applyWindowIcon = [](const char *path) { apply(path); };
    if (GetFileAttributesA("icon.ico") == INVALID_FILE_ATTRIBUTES)
        return;
    std::thread([] {
        for (int i = 0; i < 600 && !apply("icon.ico"); ++i)
            Sleep(100);
    }).detach();
}

} // namespace
#endif
