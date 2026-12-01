// CancelableDelay.h
// Likeness
//
// A deadline that can be called off. Core/ActorSliders waits at most N seconds
// for RaceMenu's answer; the wait used to be a detached thread that slept the
// whole time and posted its "timed out" task even after the read had settled
// in a few milliseconds, so the log got a line ~10 s after every read. This
// thread wakes as soon as Cancel() is called and then posts nothing.
//
// Pure logic: no engine type, so the tests drive it with short times.

#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace Likeness::Core
{
    class CancelableDelay
    {
    public:
        // Starts a detached thread: after a_delay, a_onElapsed runs ON THAT
        // THREAD unless Cancel() was called first. The returned handle is the
        // only way to cancel; dropping it does not stop the deadline.
        static std::shared_ptr<CancelableDelay> Start(
            std::chrono::milliseconds a_delay, std::function<void()> a_onElapsed)
        {
            auto delay = std::shared_ptr<CancelableDelay>(new CancelableDelay());
            std::thread([delay, a_delay, onElapsed = std::move(a_onElapsed)]() {
                std::unique_lock lock(delay->m_mutex);
                const bool cancelled = delay->m_cv.wait_for(
                    lock, a_delay, [&] { return delay->m_cancelled; });
                lock.unlock();
                if (!cancelled && onElapsed) {
                    onElapsed();
                }
            }).detach();
            return delay;
        }

        // Safe from any thread, any number of times. A deadline that already
        // fired is not undone (its callback has run or is running).
        void Cancel()
        {
            {
                std::lock_guard lock(m_mutex);
                m_cancelled = true;
            }
            m_cv.notify_all();
        }

    private:
        CancelableDelay() = default;

        std::mutex              m_mutex;
        std::condition_variable m_cv;
        bool                    m_cancelled{ false };
    };
}
