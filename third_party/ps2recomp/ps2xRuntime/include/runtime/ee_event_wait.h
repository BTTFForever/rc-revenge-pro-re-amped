#pragma once
// What the game thread waits on between fields (EeScheduler): an event, or a point in time. A condition variable's timed
// wait comes back 1 ms late on Windows (median; up to 2 ms), a large part of a 240 Hz picture's 4.2 ms, so there the wait
// is a high-resolution timer, with what it leaves yielded away. One waiting thread; any may notify.

#include <chrono>
#include <condition_variable>
#include <mutex>

class EeEventWait
{
public:
    using Clock = std::chrono::steady_clock;

    EeEventWait();
    ~EeEventWait();
    EeEventWait(const EeEventWait &) = delete;
    EeEventWait &operator=(const EeEventWait &) = delete;

    void notify_one();
    void notify_all() { notify_one(); }

    template <typename Ready>
    void wait(std::unique_lock<std::mutex> &lock, Ready ready)
    {
        while (!ready())
            waitOnce(lock, Clock::time_point::max());
    }
    // False: the time came before `ready` held.
    template <typename Ready>
    bool wait_until(std::unique_lock<std::mutex> &lock, Clock::time_point deadline, Ready ready)
    {
        while (!ready())
        {
            if (Clock::now() >= deadline)
                return false;
            waitOnce(lock, deadline);
        }
        return true;
    }

private:
    void waitOnce(std::unique_lock<std::mutex> &lock, Clock::time_point deadline); // may come back early
    std::condition_variable m_cv;
    void *m_event = nullptr, *m_timer = nullptr; // Windows
};
