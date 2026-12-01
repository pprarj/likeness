// Offline tests for Panel/SettledRead.h - the "read after the queue turned
// over" helper behind the focus diagnostics.
//
// The fake queue drains the way SKSE64's BSTaskPool::ProcessTasks does: one
// drain per simulated frame, "while not empty, pop and run", so a task added
// from inside a task runs in the same drain. The first case pins that model
// (it is what made the old LogSettled read pre-command values); the others
// check the helper lands in later drains, from inside a task as the close
// path calls it, and still reports when the queue never runs.

#include "Panel/SettledRead.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <iostream>
#include <string>

namespace
{
    int g_failures = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    class FakeQueue
    {
    public:
        void Post(std::function<void()> a_task)
        {
            std::lock_guard lock(m_mutex);
            m_tasks.push_back(std::move(a_task));
        }

        // One simulated frame: drain until empty.
        void DrainOnce()
        {
            ++m_drain;
            for (;;) {
                std::function<void()> task;
                {
                    std::lock_guard lock(m_mutex);
                    if (m_tasks.empty()) {
                        return;
                    }
                    task = std::move(m_tasks.front());
                    m_tasks.pop_front();
                }
                task();
            }
        }

        int Drain() const { return m_drain.load(); }

    private:
        std::mutex m_mutex;
        std::deque<std::function<void()>> m_tasks;
        std::atomic<int> m_drain{ 0 };
    };

    // Runs frames on a thread until Stop(), ~2 ms apart.
    class Pump
    {
    public:
        explicit Pump(FakeQueue& a_q) :
            m_thread([this, &a_q] {
                while (!m_stop) {
                    a_q.DrainOnce();
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            })
        {}
        void Stop()
        {
            m_stop = true;
            m_thread.join();
        }

    private:
        std::atomic<bool> m_stop{ false };
        std::thread m_thread;
    };

    using namespace Likeness::Panel;

    void TestSameDrainModel()
    {
        FakeQueue q;
        int outer = -1, inner = -1;
        q.Post([&] {
            outer = q.Drain();
            q.Post([&] { inner = q.Drain(); });
        });
        q.DrainOnce();
        Check(outer == 1 && inner == 1, "model: a task added from inside a task runs in the same drain");
    }

    void TestLandsInLaterDrain()
    {
        FakeQueue q;
        Pump pump(q);
        std::atomic<int> callDrain{ -1 }, readDrain{ -1 }, readCount{ -1 };
        std::atomic<bool> done{ false };
        std::thread helper;
        SettleOptions opt;
        opt.gap = std::chrono::milliseconds(10);

        // Called from inside a task, like Overlay::OnJsClose -> Dismiss.
        q.Post([&] {
            callDrain = q.Drain();
            helper = StartSettledRead(
                [&q](std::function<void()> f) { q.Post(std::move(f)); },
                [&](int a_drains) {
                    readDrain = q.Drain();
                    readCount = a_drains;
                    done = true;
                },
                opt);
        });
        for (int i = 0; i < 500 && !done; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (helper.joinable()) {
            helper.join();
        }
        pump.Stop();
        Check(done, "read ran");
        Check(readCount == 2, "reports the two ticks that ran (got " + std::to_string(readCount) + ")");
        Check(readDrain > callDrain,
            "read ran in a later drain than the call (call " + std::to_string(callDrain) +
                ", read " + std::to_string(readDrain) + ")");
        Check(readDrain >= callDrain + 2,
            "read ran at least two drains later (" + std::to_string(readDrain - callDrain) + ")");
    }

    void TestQueueNeverRuns()
    {
        std::atomic<int> posts{ 0 };
        SettleOptions opt;
        opt.gap = std::chrono::milliseconds(1);
        opt.timeout = std::chrono::milliseconds(30);
        auto t = StartSettledRead(
            [&](std::function<void()>) { ++posts; },  // swallows everything
            [](int) {}, opt);
        t.join();
        Check(posts == 2, "dead queue: one tick, then the read is still posted (posts " + std::to_string(posts) + ")");
    }
}

int main()
{
    TestSameDrainModel();
    TestLandsInLaterDrain();
    TestQueueNeverRuns();
    std::cout << (g_failures == 0 ? "OK" : "FAILED") << " (" << g_failures << " failures)\n";
    return g_failures == 0 ? 0 : 1;
}
