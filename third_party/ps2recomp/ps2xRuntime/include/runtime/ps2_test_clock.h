#pragma once

// RC (the reference corpus): PS2X_TEST_CLOCK=1, a test aid. The game's time comes from its own vertical blanks instead
// of the host's clock, so two runs of one build with the same input are the same run, tick for tick.
// - EeScheduler never waits for the host: an idle machine steps straight to its next event, so a run goes as fast as
//   the computer can (PS2X_TEST_CLOCK_PACE=1 holds each field to its real time, to watch one).
// - The cycles the emulated code is charged are divided by PS2X_TEST_CLOCK_DIV (default 16), so no frame runs into the
//   next field because of them, and code that moves from recompiled to native does not change the game's time.
// - now() is the latest vertical blank's time. Everything that would read the host's clock and reaches the game, its
//   picture lists or its sound reads now() (or uses testclock::Clock in steady_clock's place).
// Off (the default), now() is steady_clock::now() and nothing changes.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>

namespace ps2x::testclock
{
    inline bool on() noexcept
    {
        static const bool value = []
        {
            const char *v = std::getenv("PS2X_TEST_CLOCK");
            return v && *v && *v != '0';
        }();
        return value;
    }

    inline bool paced() noexcept
    {
        static const bool value = []
        {
            const char *v = std::getenv("PS2X_TEST_CLOCK_PACE");
            return v && *v && *v != '0';
        }();
        return value;
    }

    inline uint32_t cycleDivisor() noexcept
    {
        static const uint32_t value = []
        {
            const char *v = std::getenv("PS2X_TEST_CLOCK_DIV");
            const long n = v && *v ? std::strtol(v, nullptr, 10) : 16;
            return static_cast<uint32_t>(n < 1 ? 1 : n > 1024 ? 1024 : n);
        }();
        return value;
    }

    inline std::atomic<int64_t> g_fieldNs{0}; // the latest vertical blank, in nanoseconds of EE time since the reset

    inline int64_t fieldNanoseconds() noexcept { return g_fieldNs.load(std::memory_order_acquire); }

    struct Clock
    {
        using duration = std::chrono::steady_clock::duration;
        using rep = duration::rep;
        using period = duration::period;
        using time_point = std::chrono::steady_clock::time_point;
        static constexpr bool is_steady = true;

        static time_point now() noexcept
        {
            if (!on())
                return std::chrono::steady_clock::now();
            // Never the epoch itself, which some users take for "not set".
            return time_point(std::chrono::duration_cast<duration>(std::chrono::nanoseconds(1000000000ll + fieldNanoseconds())));
        }
    };
}
