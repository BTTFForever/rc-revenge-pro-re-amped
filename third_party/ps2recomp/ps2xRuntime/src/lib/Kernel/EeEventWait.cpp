#include "runtime/ee_event_wait.h"
#include "runtime/ps2_hitch_log.h"

#include <cstdlib>
#include <cstring>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

EeEventWait::EeEventWait()
{
    const char *const off = std::getenv("RC_EXACT_WAIT"); // 0: the condition variable, as before
    if (off && std::strcmp(off, "0") == 0)
        return;
    m_timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    if (m_timer) // (Windows 10 1803 or later)
        m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

EeEventWait::~EeEventWait()
{
    if (m_event)
        CloseHandle(m_event);
    if (m_timer)
        CloseHandle(m_timer);
}

void EeEventWait::notify_one()
{
    if (m_event)
        SetEvent(m_event); // stays set until the waiting thread takes it, so none is lost
    else
        m_cv.notify_one();
}

void EeEventWait::waitOnce(std::unique_lock<std::mutex> &lock, Clock::time_point deadline)
{
    if (!m_event)
    {
        if (deadline == Clock::time_point::max())
            m_cv.wait(lock);
        else
            m_cv.wait_until(lock, deadline);
        return;
    }
    // RC_HITCH_LOG: the game's work since the last wait, and how late this one comes back.
    static uint64_t cycles = 0u;
    static Clock::time_point back{};
    if (ps2x::hitch::on() && back != Clock::time_point{})
        if (const double ms = std::chrono::duration<double, std::milli>(Clock::now() - back).count(); ms > ps2x::hitch::limitMs())
            ps2x::hitch::note("game: work between waits", ms, ps2x::hitch::threadCycles() - cycles);
    lock.unlock();
    if (deadline == Clock::time_point::max())
        WaitForSingleObject(m_event, INFINITE);
    else
    {
        // The timer is late itself (0.26 ms at the median, 0.5 at most): set it a little before, then yield what is left.
        constexpr auto kLate = std::chrono::microseconds(300);
        const auto left = deadline - Clock::now() - kLate;
        bool taken = false;
        if (left > std::chrono::microseconds(100))
        {
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>(std::chrono::duration_cast<std::chrono::nanoseconds>(left).count() / 100);
            SetWaitableTimer(m_timer, &due, 0, nullptr, nullptr, FALSE);
            const HANDLE both[2] = {m_event, m_timer};
            taken = WaitForMultipleObjects(2, both, FALSE, INFINITE) == WAIT_OBJECT_0;
        }
        while (!taken && Clock::now() < deadline)
        {
            taken = WaitForSingleObject(m_event, 0) == WAIT_OBJECT_0;
            std::this_thread::yield();
        }
    }
    if (ps2x::hitch::on())
    {
        back = Clock::now();
        cycles = ps2x::hitch::threadCycles();
        if (deadline != Clock::time_point::max() && back - deadline > std::chrono::milliseconds(2))
            ps2x::hitch::note("game: wait came back late by", std::chrono::duration<double, std::milli>(back - deadline).count(), 0u);
    }
    lock.lock();
}
#else
EeEventWait::EeEventWait() = default;
EeEventWait::~EeEventWait() = default;
void EeEventWait::notify_one() { m_cv.notify_one(); }
void EeEventWait::waitOnce(std::unique_lock<std::mutex> &lock, Clock::time_point deadline)
{
    if (deadline == Clock::time_point::max())
        m_cv.wait(lock);
    else
        m_cv.wait_until(lock, deadline);
}
#endif
