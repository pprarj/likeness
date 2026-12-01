// SettledRead.h
// Likeness
//
// "Read this after the queue has really turned over", for the focus
// diagnostics in the two backends. Pure logic: the queue is a parameter, so
// tests drive a fake one and the backends hand it SKSE's.
//
// Why this exists: LogSettled used to call AddTask and read inside the task.
// The close path already runs inside a task (Overlay::OnJsClose -> RunOnGame),
// and SKSE drains its queue with "while not empty, pop and run" (SKSE64
// Hooks_Threads.cpp, BSTaskPool::ProcessTasks; the queue is not swapped
// before running). A task added from inside a task therefore runs in the SAME
// drain, before the asynchronous Unfocus has settled, and the read logs the
// pre-command value (V018) at the same millisecond as the close.
//
// What does not work: re-posting from inside a task (same drain again). What
// works: a helper thread that waits a short real-time gap, posts one tick,
// waits for that tick to have run, and repeats. Each tick is posted from
// outside the queue after the previous one ran, so it lands in a later drain
// unless one drain outlasts the gap. The final read is posted the same way.
// The count of confirmed ticks is what the log reports as "drains" - an
// approximation (ticks separated by >= gap), not a frame counter; CommonLib
// has no per-frame hook to count frames with.

#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace Likeness::Panel
{
	using QueuePost = std::function<void(std::function<void()>)>;

	struct SettleOptions
	{
		int drains = 2;                          // ticks to see run before the read
		std::chrono::milliseconds gap{ 25 };     // real time between posts (> one frame at 40 fps)
		std::chrono::milliseconds timeout{ 2000 };  // per tick; the queue is not running
	};

	// Starts the waiting thread and returns it; the caller detaches it (the
	// backends) or joins it (tests). a_read runs through a_post, so on the
	// game thread, with the number of ticks that were confirmed to have run.
	// If a tick never runs within the timeout, a_read is still posted, with
	// the count reached so far, so the log says how far the wait got.
	inline std::thread StartSettledRead(
		QueuePost a_post, std::function<void(int a_drains)> a_read, SettleOptions a_opt = {})
	{
		struct Shared
		{
			std::mutex mutex;
			std::condition_variable cv;
			int ran = 0;
		};
		auto shared = std::make_shared<Shared>();

		return std::thread([shared, post = std::move(a_post), read = std::move(a_read), a_opt]() {
			for (int i = 1; i <= a_opt.drains; ++i) {
				std::this_thread::sleep_for(a_opt.gap);
				post([shared]() {
					{
						std::lock_guard lock(shared->mutex);
						++shared->ran;
					}
					shared->cv.notify_all();
				});
				std::unique_lock lock(shared->mutex);
				if (!shared->cv.wait_for(lock, a_opt.timeout, [&] { return shared->ran >= i; })) {
					break;
				}
			}
			std::this_thread::sleep_for(a_opt.gap);
			int ran = 0;
			{
				std::lock_guard lock(shared->mutex);
				ran = shared->ran;
			}
			post([read, ran]() { read(ran); });
		});
	}
}
