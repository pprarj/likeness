// FocusWatch.h
// Likeness
//
// Does the panel still hold the framework's focus? Pure logic: the caller reads
// the framework and says what it read and when; the watch says what that means.
//
// Why it exists: Prisma UI does not tell a view that another view took its
// focus. Another plugin's view can take it while this panel is open and then
// let it go, and nobody has it: the panel stays on screen, Prisma's cursor is
// not drawn any more, and the game's own cursor comes back UNDER the panel.
// Closing and opening the panel again was the only way out. Magelight UI
// reports the loss (UIModeExited) and the panel closes there; with the watch
// it closes on Prisma too.
//
//  - Begin() when the focus command was issued. The reads before kFirstRead
//    are skipped: the command is asynchronous and the first reads are stale.
//  - The focus counts as held from the first read that says so.
//  - It counts as lost after kMisses reads in a row that deny it, so one odd
//    read never closes the panel.
//  - A focus that never arrives is reported once, after kGiveUp; the watch
//    keeps reading.

#pragma once

#include <chrono>

namespace Likeness::Panel
{
	class FocusWatch
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr std::chrono::milliseconds kFirstRead{ 150 };
		static constexpr std::chrono::milliseconds kInterval{ 100 };
		static constexpr std::chrono::milliseconds kGiveUp{ 2000 };
		static constexpr int                       kMisses = 2;

		enum class Event
		{
			kNone,
			kGained,  // the first read that says the panel has the focus
			kLost,    // it had the focus and does not any more
			kNever,   // it never arrived (once)
		};

		void Begin(Clock::time_point a_now)
		{
			m_on = true;
			m_held = false;
			m_reported = false;
			m_misses = 0;
			m_begun = a_now;
			m_next = a_now + kFirstRead;
		}

		void Stop()
		{
			m_on = false;
			m_held = false;
		}

		// Time for another read. Cheap, so it can be asked on every input poll.
		[[nodiscard]] bool Due(Clock::time_point a_now) const { return m_on && a_now >= m_next; }

		[[nodiscard]] bool Held() const { return m_on && m_held; }

		Event OnRead(bool a_hasFocus, Clock::time_point a_now)
		{
			if (!m_on) {
				return Event::kNone;
			}
			m_next = a_now + kInterval;
			if (a_hasFocus) {
				m_misses = 0;
				if (!m_held) {
					m_held = true;
					return Event::kGained;
				}
				return Event::kNone;
			}
			if (m_held) {
				if (++m_misses >= kMisses) {
					Stop();
					return Event::kLost;
				}
				return Event::kNone;
			}
			if (!m_reported && a_now - m_begun >= kGiveUp) {
				m_reported = true;
				return Event::kNever;
			}
			return Event::kNone;
		}

	private:
		bool              m_on{ false };
		bool              m_held{ false };
		bool              m_reported{ false };
		int               m_misses{ 0 };
		Clock::time_point m_begun{};
		Clock::time_point m_next{};
	};
}
