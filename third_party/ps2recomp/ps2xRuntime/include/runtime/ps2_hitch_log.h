#pragma once
// RC_HITCH_LOG=<ms>, a test aid: every stage of a picture that took longer than that, a line each on stderr:
//   [hitch] <steady clock, s> <thread's stage> <ms passed> ms, <ms> ms of it on a processor
// So a stage that worked, one that waited, and one whose thread was pushed off its processor are told apart. Off (the
// default) it is a null test.

#include <chrono>
#include <cstdint>

namespace ps2x::hitch
{
    double limitMs() noexcept; // 0: off
    inline bool on() noexcept { return limitMs() > 0.0; }
    uint64_t threadCycles() noexcept; // this thread's time on a processor, in cycles
    void note(const char *stage, double ms, uint64_t cycles) noexcept;

    class Stage
    {
    public:
        explicit Stage(const char *name) noexcept : m_name(on() ? name : nullptr)
        {
            if (m_name)
            {
                m_cycles = threadCycles();
                m_start = std::chrono::steady_clock::now();
            }
        }
        ~Stage()
        {
            if (!m_name)
                return;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_start).count();
            if (ms > limitMs())
                note(m_name, ms, threadCycles() - m_cycles);
        }
        Stage(const Stage &) = delete;
        Stage &operator=(const Stage &) = delete;

    private:
        const char *m_name;
        uint64_t m_cycles = 0u;
        std::chrono::steady_clock::time_point m_start;
    };
}
