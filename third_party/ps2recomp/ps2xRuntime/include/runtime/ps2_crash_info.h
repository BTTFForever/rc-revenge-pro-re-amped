#pragma once
// What a crash report says of the run (platform/crash_report.cpp, Windows): short texts kept ready by whoever knows them,
// so that nothing has to be worked out, or allocated, once the game has crashed. Elsewhere nobody reads them.

#include <cstddef>

namespace ps2x::crashinfo
{
    inline char g_renderer[160];  // the renderer in use
    inline char g_gpu[512];       // the graphics card and its driver
    inline char g_settings[1024]; // the main settings, as in the session log

    template <size_t N>
    void set(char (&text)[N], const char *value) noexcept
    {
        size_t n = 0;
        for (; value && value[n] && n < N - 1; ++n)
            text[n] = value[n];
        text[n] = '\0';
    }

    // RC_CRASH_TEST (docs/TESTING.md): crashes on purpose, at one of these places. Null in normal runs.
    enum class Place { GameFrame, Reader, Window };
    inline void (*g_test)(Place) = nullptr;
    inline void test(Place place)
    {
        if (g_test) [[unlikely]]
            g_test(place);
    }
}
