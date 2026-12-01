// MouseShield.h
// Likeness
//
// Which mouse events the menu under the panel may not see. Pure logic; the
// menu hook (RaceMenuShield.cpp) feeds it and counts what it decides.
//
// A press and its release stay together: a release is kept from the menu when
// its press was, even if the panel closed in between, and a release whose
// press the menu did see still reaches it, so the menu is never left dragging.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Likeness::Panel
{
	class MouseShield
	{
	public:
		enum class Kind
		{
			kMove,
			kDown,
			kUp,
			kWheel,
			kCount
		};

		struct Counts
		{
			std::array<std::uint32_t, static_cast<std::size_t>(Kind::kCount)> kept{};
			std::uint32_t passedReleases{ 0 };  // releases whose press the menu saw
			std::uint32_t passedOther{ 0 };     // keys, characters, user events

			[[nodiscard]] std::uint32_t Kept(Kind a_kind) const
			{
				return kept[static_cast<std::size_t>(a_kind)];
			}
		};

		// Raising starts a new count.
		void Raise()
		{
			if (!m_up) {
				m_counts = {};
			}
			m_up = true;
		}

		void Lower() { m_up = false; }

		[[nodiscard]] bool Up() const { return m_up; }

		[[nodiscard]] const Counts& Seen() const { return m_counts; }

		// True: the menu must not see this event.
		bool Keep(Kind a_kind, std::uint32_t a_button)
		{
			const std::uint32_t bit = a_button < 32 ? (1u << a_button) : 0u;
			if (a_kind == Kind::kUp) {
				if (bit && (m_pressed & bit)) {
					m_pressed &= ~bit;
					Count(a_kind);
					return true;
				}
				if (m_up) {
					++m_counts.passedReleases;
				}
				return false;
			}
			if (!m_up) {
				if (a_kind == Kind::kDown) {
					m_pressed &= ~bit;
				}
				return false;
			}
			if (a_kind == Kind::kDown) {
				m_pressed |= bit;
			}
			Count(a_kind);
			return true;
		}

		// An event that is not the mouse, passed on while the shield is up.
		void Other()
		{
			if (m_up) {
				++m_counts.passedOther;
			}
		}

	private:
		void Count(Kind a_kind) { ++m_counts.kept[static_cast<std::size_t>(a_kind)]; }

		bool          m_up{ false };
		std::uint32_t m_pressed{ 0 };
		Counts        m_counts{};
	};
}
