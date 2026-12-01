// Offline tests for Core/CancelableDelay.h - the deadline of the extended
// slider read (B13 item 1: the deadline used to fire ~10 s after a read that
// had settled in milliseconds and log a "timed out ... already settled" line).

#include "Core/CancelableDelay.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

namespace
{
    using namespace std::chrono_literals;

    int g_failures = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    // Polls up to a_limit for the flag; true if it was set.
    bool WaitFor(const std::atomic<bool>& a_flag, std::chrono::milliseconds a_limit)
    {
        const auto end = std::chrono::steady_clock::now() + a_limit;
        while (std::chrono::steady_clock::now() < end) {
            if (a_flag.load()) {
                return true;
            }
            std::this_thread::sleep_for(2ms);
        }
        return a_flag.load();
    }
}

int main()
{
    std::cout << "cancelable_delay_tests\n";

    {
        // Not cancelled: fires, and not before its time.
        std::atomic<bool> fired{ false };
        const auto start = std::chrono::steady_clock::now();
        auto delay = Likeness::Core::CancelableDelay::Start(60ms, [&]() { fired = true; });
        Check(!fired.load(), "does not fire at once");
        Check(WaitFor(fired, 2000ms), "fires when nobody cancels it");
        const auto took = std::chrono::steady_clock::now() - start;
        Check(took >= 50ms, "fires after about the delay, not before");
    }

    {
        // Cancelled well before the deadline: never fires.
        std::atomic<bool> fired{ false };
        auto delay = Likeness::Core::CancelableDelay::Start(150ms, [&]() { fired = true; });
        delay->Cancel();
        std::this_thread::sleep_for(400ms);
        Check(!fired.load(), "cancelled before the deadline never fires");
    }

    {
        // Cancel is idempotent and safe after the deadline fired.
        std::atomic<bool> fired{ false };
        auto delay = Likeness::Core::CancelableDelay::Start(20ms, [&]() { fired = true; });
        Check(WaitFor(fired, 2000ms), "short deadline fires");
        delay->Cancel();
        delay->Cancel();
        Check(true, "Cancel after the deadline fired, twice, is harmless");
    }

    {
        // Cancel wakes the thread at once: the shared state goes away with the
        // last owner, so a long deadline leaves nothing waiting on the test.
        std::atomic<bool> fired{ false };
        const auto start = std::chrono::steady_clock::now();
        auto delay = Likeness::Core::CancelableDelay::Start(60s, [&]() { fired = true; });
        delay->Cancel();
        delay.reset();
        std::this_thread::sleep_for(50ms);
        Check(!fired.load(), "a 60 s deadline cancelled at once does not fire");
        Check(std::chrono::steady_clock::now() - start < 5s, "and the test did not wait for it");
    }

    std::cout << (g_failures == 0 ? "ALL PASSED\n" : "FAILURES\n");
    return g_failures == 0 ? 0 : 1;
}
