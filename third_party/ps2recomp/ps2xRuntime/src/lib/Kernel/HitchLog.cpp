#include "runtime/ps2_hitch_log.h"

#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#endif

namespace ps2x::hitch
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
#ifdef _WIN32
        const uint64_t g_cycles0 = __rdtsc();
#else
        const uint64_t g_cycles0 = 0u;
#endif
        const Clock::time_point g_time0 = Clock::now();
    }

    double limitMs() noexcept
    {
        static const double value = []
        {
            const char *v = std::getenv("RC_HITCH_LOG");
            return v ? std::atof(v) : 0.0;
        }();
        return value;
    }

    uint64_t threadCycles() noexcept
    {
#ifdef _WIN32
        ULONG64 cycles = 0;
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
        return cycles;
#else
        return 0u;
#endif
    }

    void note(const char *stage, double ms, uint64_t cycles) noexcept
    {
        const Clock::time_point now = Clock::now();
        double busy = -1.0;
#ifdef _WIN32
        const double passed = std::chrono::duration<double, std::milli>(now - g_time0).count();
        busy = static_cast<double>(cycles) * passed / static_cast<double>(__rdtsc() - g_cycles0);
#endif
        std::fprintf(stderr, "[hitch] %.4f %s %.2f ms, %.2f ms of it on a processor\n",
                     std::chrono::duration<double>(now - g_time0).count(), stage, ms, busy);
    }
}
