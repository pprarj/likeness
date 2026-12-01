// HotkeyGate.h
// Likeness
//
// When a press of the overlay hotkey acts. Pure logic: the caller says what the
// input sink saw (key down, key up) and whether the panel is open; the gate
// says whether that is the moment to toggle.
//
// Why it exists (B14 / D104): the sink used to toggle on the key DOWN. A panel
// that opens on the down takes the keyboard before the key comes up, so the up
// can go to the page instead of the game's input queue and the key stays
// "down" for whoever else reads that queue (the Lifecast bench saw keysDown 80
// after every window). Opening on the UP means the page does not exist yet
// when the key is released: the game sees the whole press.
//
//  - Panel closed: the down only arms the gate; the up that follows opens.
//  - Panel open: the down closes at once (this is the press that reached the
//    sink because the page did not have the keyboard) and its up is swallowed
//    so it cannot reopen.
//  - An up with no armed down (the page closed the panel on the key down and
//    the up reached the sink afterwards) does nothing.
//  - An armed down older than kMaxHold is stale: the up is not trusted.

#pragma once

#include <chrono>

namespace Likeness::Core
{
    class HotkeyGate
    {
    public:
        using Clock = std::chrono::steady_clock;

        static constexpr std::chrono::milliseconds kMaxHold{ 3000 };

        enum class Action
        {
            kNone,
            kToggle,
        };

        struct Decision
        {
            Action      action{ Action::kNone };
            const char* why{ "" };  // for the log
        };

        Decision OnDown(bool a_panelOpen, Clock::time_point a_now)
        {
            if (a_panelOpen) {
                m_armed      = false;
                m_swallowUp  = true;
                return { Action::kToggle, "key down while the panel is open - closing" };
            }
            m_armed     = true;
            m_swallowUp = false;
            m_downAt    = a_now;
            return { Action::kNone, "key down - armed, the panel opens on the key up" };
        }

        Decision OnUp(bool a_panelOpen, Clock::time_point a_now)
        {
            if (m_swallowUp) {
                m_swallowUp = false;
                return { Action::kNone, "key up of the press that closed the panel" };
            }
            if (!m_armed) {
                return { Action::kNone, "key up with no key down seen here (the page took the press)" };
            }
            m_armed = false;
            if (a_now - m_downAt > kMaxHold) {
                return { Action::kNone, "key up too long after its key down - ignored" };
            }
            if (a_panelOpen) {
                return { Action::kNone, "key up while the panel is already open" };
            }
            return { Action::kToggle, "key up - opening" };
        }

    private:
        bool             m_armed{ false };
        bool             m_swallowUp{ false };
        Clock::time_point m_downAt{};
    };
}
