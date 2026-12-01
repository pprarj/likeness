#pragma once

// DirectInput scancode <-> human key name table.
//
// Why this exists: the overlay hotkey was configurable from the first
// release, but only as a raw decimal DirectInput scancode
// ("overlayHotkeyScancode": 80). That is configurable in the technical
// sense and unusable in the practical one - a player has no way to know
// that F10 is 68 or that Home is 199, and nothing in the shipped config
// told them. Nexus feedback (2026-08-12) asked for a hotkey they could
// actually pick; this module is what makes "overlayHotkey": "F10" work.
//
// Pure logic, no engine includes - compiles in the offline test harness.
// The codes are DirectInput (DIK_*) scancodes, which is what
// RE::ButtonEvent::GetIDCode() reports for keyboard devices.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Likeness::KeyNames
{
    // Resolves a config value to a DirectInput scancode.
    //
    // Accepts, in this order:
    //   - a key name, case-insensitive, ignoring spaces/underscores/dashes
    //     ("F10", "Numpad2", "numpad 2", "left_shift", "PageUp");
    //   - a common alias ("esc", "return", "pgdn", "del", "up", "num5");
    //   - a plain decimal number as text ("80");
    //   - a hex number as text ("0x50", "0X50").
    //
    // Returns nullopt when nothing matches, so the caller can warn and keep
    // its default instead of silently binding scancode 0 (which is not a
    // key and would make the hotkey dead).
    [[nodiscard]] std::optional<std::uint32_t> ToScancode(const std::string& a_text);

    // Display name for a scancode ("Numpad 2", "F10", "Left Shift"), for the
    // status line in the overlay and for the log. Returns an empty string
    // for codes not in the table - the caller decides how to render those
    // (the overlay falls back to "scancode 0x..").
    [[nodiscard]] std::string ToName(std::uint32_t a_scancode);

    // Canonical CONFIG spelling for a scancode ("Numpad2", "LeftShift") -
    // what a player should type into Likeness.jsonc. Differs from ToName
    // only in that it has no spaces. Empty string for codes not in the
    // table.
    [[nodiscard]] std::string ToConfigName(std::uint32_t a_scancode);

    // Every canonical config spelling, in table order. Used by the offline
    // tests to prove the table round-trips; also the natural source for a
    // generated documentation list.
    [[nodiscard]] std::vector<std::string> AllConfigNames();

    // The browser keyCode(s) the panel page sees for a scancode, so the page
    // can close on the hotkey the way it closes on Escape: the hotkey press
    // goes to the page while the panel holds the keyboard, never to the
    // game's input sink. keyCodes is what any press of the key reports
    // (US layout, Windows virtual-key values); numpadKeyCodes is what a
    // numpad key reports with NumLock off (Numpad 2 -> Down), matched by the
    // page only for a press located on the numpad. Both empty for codes not
    // in the table.
    struct BrowserKeys
    {
        std::vector<int> keyCodes;
        std::vector<int> numpadKeyCodes;
    };
    [[nodiscard]] BrowserKeys ToBrowserKeys(std::uint32_t a_scancode);
}
