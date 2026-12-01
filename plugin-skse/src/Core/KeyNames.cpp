#include "KeyNames.h"

#include <cctype>

namespace Likeness::KeyNames
{
    namespace
    {
        struct Entry
        {
            std::uint32_t code;
            const char*   configName;   // canonical spelling for the config
            const char*   displayName;  // what the UI/log shows
        };

        // DirectInput (DIK_*) scancodes. Codes above 0x7F are the extended
        // set (the arrow/navigation block and the right-hand modifiers),
        // which is why Home is 0xC7 and not something adjacent to End.
        //
        // Deliberately NOT listed: PrintScreen/Pause (unreliable scancodes),
        // and the Windows/Menu keys (the game does not route them). Anything
        // missing here is still bindable by number - ToScancode falls through
        // to parsing "0x.." / decimal.
        constexpr Entry kTable[] = {
            { 0x01, "Escape", "Escape" },

            { 0x3B, "F1", "F1" },
            { 0x3C, "F2", "F2" },
            { 0x3D, "F3", "F3" },
            { 0x3E, "F4", "F4" },
            { 0x3F, "F5", "F5" },
            { 0x40, "F6", "F6" },
            { 0x41, "F7", "F7" },
            { 0x42, "F8", "F8" },
            { 0x43, "F9", "F9" },
            { 0x44, "F10", "F10" },
            { 0x57, "F11", "F11" },
            { 0x58, "F12", "F12" },

            { 0x29, "Tilde", "Tilde" },
            { 0x02, "1", "1" },
            { 0x03, "2", "2" },
            { 0x04, "3", "3" },
            { 0x05, "4", "4" },
            { 0x06, "5", "5" },
            { 0x07, "6", "6" },
            { 0x08, "7", "7" },
            { 0x09, "8", "8" },
            { 0x0A, "9", "9" },
            { 0x0B, "0", "0" },
            { 0x0C, "Minus", "Minus" },
            { 0x0D, "Equals", "Equals" },
            { 0x0E, "Backspace", "Backspace" },

            { 0x0F, "Tab", "Tab" },
            { 0x10, "Q", "Q" },
            { 0x11, "W", "W" },
            { 0x12, "E", "E" },
            { 0x13, "R", "R" },
            { 0x14, "T", "T" },
            { 0x15, "Y", "Y" },
            { 0x16, "U", "U" },
            { 0x17, "I", "I" },
            { 0x18, "O", "O" },
            { 0x19, "P", "P" },
            { 0x1A, "LeftBracket", "Left Bracket" },
            { 0x1B, "RightBracket", "Right Bracket" },
            { 0x1C, "Enter", "Enter" },

            { 0x1D, "LeftControl", "Left Control" },
            { 0x1E, "A", "A" },
            { 0x1F, "S", "S" },
            { 0x20, "D", "D" },
            { 0x21, "F", "F" },
            { 0x22, "G", "G" },
            { 0x23, "H", "H" },
            { 0x24, "J", "J" },
            { 0x25, "K", "K" },
            { 0x26, "L", "L" },
            { 0x27, "Semicolon", "Semicolon" },
            { 0x28, "Apostrophe", "Apostrophe" },
            { 0x2B, "Backslash", "Backslash" },

            { 0x2A, "LeftShift", "Left Shift" },
            { 0x2C, "Z", "Z" },
            { 0x2D, "X", "X" },
            { 0x2E, "C", "C" },
            { 0x2F, "V", "V" },
            { 0x30, "B", "B" },
            { 0x31, "N", "N" },
            { 0x32, "M", "M" },
            { 0x33, "Comma", "Comma" },
            { 0x34, "Period", "Period" },
            { 0x35, "Slash", "Slash" },
            { 0x36, "RightShift", "Right Shift" },

            { 0x38, "LeftAlt", "Left Alt" },
            { 0x39, "Space", "Space" },
            { 0x3A, "CapsLock", "Caps Lock" },
            { 0x45, "NumLock", "Num Lock" },
            { 0x46, "ScrollLock", "Scroll Lock" },
            { 0x9D, "RightControl", "Right Control" },
            { 0xB8, "RightAlt", "Right Alt" },

            { 0xC7, "Home", "Home" },
            { 0xCF, "End", "End" },
            { 0xC9, "PageUp", "Page Up" },
            { 0xD1, "PageDown", "Page Down" },
            { 0xD2, "Insert", "Insert" },
            { 0xD3, "Delete", "Delete" },
            { 0xC8, "UpArrow", "Up Arrow" },
            { 0xD0, "DownArrow", "Down Arrow" },
            { 0xCB, "LeftArrow", "Left Arrow" },
            { 0xCD, "RightArrow", "Right Arrow" },

            { 0x52, "Numpad0", "Numpad 0" },
            { 0x4F, "Numpad1", "Numpad 1" },
            { 0x50, "Numpad2", "Numpad 2" },
            { 0x51, "Numpad3", "Numpad 3" },
            { 0x4B, "Numpad4", "Numpad 4" },
            { 0x4C, "Numpad5", "Numpad 5" },
            { 0x4D, "Numpad6", "Numpad 6" },
            { 0x47, "Numpad7", "Numpad 7" },
            { 0x48, "Numpad8", "Numpad 8" },
            { 0x49, "Numpad9", "Numpad 9" },
            { 0x4E, "NumpadPlus", "Numpad Plus" },
            { 0x4A, "NumpadMinus", "Numpad Minus" },
            { 0x37, "NumpadMultiply", "Numpad Multiply" },
            { 0xB5, "NumpadDivide", "Numpad Divide" },
            { 0x53, "NumpadDecimal", "Numpad Decimal" },
            { 0x9C, "NumpadEnter", "Numpad Enter" },
        };

        struct Alias
        {
            const char*   normalized;  // already lowercase, no separators
            std::uint32_t code;
        };

        // Spellings a player is likely to reach for that are not the
        // canonical name. Matched after the main table, so a canonical name
        // always wins.
        constexpr Alias kAliases[] = {
            { "esc", 0x01 },
            { "grave", 0x29 },
            { "backquote", 0x29 },
            { "return", 0x1C },
            { "ctrl", 0x1D },
            { "control", 0x1D },
            { "lctrl", 0x1D },
            { "rctrl", 0x9D },
            { "shift", 0x2A },
            { "lshift", 0x2A },
            { "rshift", 0x36 },
            { "alt", 0x38 },
            { "lalt", 0x38 },
            { "ralt", 0xB8 },
            { "up", 0xC8 },
            { "down", 0xD0 },
            { "left", 0xCB },
            { "right", 0xCD },
            { "pgup", 0xC9 },
            { "pgdn", 0xD1 },
            { "pagedn", 0xD1 },
            { "ins", 0xD2 },
            { "del", 0xD3 },
            { "capital", 0x3A },
            { "num0", 0x52 },
            { "num1", 0x4F },
            { "num2", 0x50 },
            { "num3", 0x51 },
            { "num4", 0x4B },
            { "num5", 0x4C },
            { "num6", 0x4D },
            { "num7", 0x47 },
            { "num8", 0x48 },
            { "num9", 0x49 },
            { "numpadadd", 0x4E },
            { "numpadsubtract", 0x4A },
            { "numpadstar", 0x37 },
            { "numpadslash", 0xB5 },
            { "numpadperiod", 0x53 },
            { "numpaddot", 0x53 },
            { "lbracket", 0x1A },
            { "rbracket", 0x1B },
        };

        // Lowercases and drops the separators a player might type between
        // words, so "Left Shift", "left_shift" and "LEFTSHIFT" all collapse
        // to the same key. Nothing else is stripped: a name that still has
        // an unexpected character simply fails to match.
        std::string Normalize(const std::string& a_text)
        {
            std::string out;
            out.reserve(a_text.size());
            for (const char ch : a_text) {
                if (ch == ' ' || ch == '_' || ch == '-' || ch == '\t') {
                    continue;
                }
                out.push_back(static_cast<char>(
                    std::tolower(static_cast<unsigned char>(ch))));
            }
            return out;
        }

        // Parses "0x50" / "80" into a scancode. Returns nullopt on anything
        // else (including a partially numeric string like "80abc", which is
        // far more likely a typo than an intent).
        std::optional<std::uint32_t> ParseNumber(const std::string& a_normalized)
        {
            if (a_normalized.empty()) {
                return std::nullopt;
            }

            int         base   = 10;
            std::size_t cursor = 0;
            if (a_normalized.size() > 2 && a_normalized[0] == '0' &&
                a_normalized[1] == 'x') {
                base   = 16;
                cursor = 2;
            }

            std::uint32_t value = 0;
            for (; cursor < a_normalized.size(); ++cursor) {
                const char ch = a_normalized[cursor];
                int        digit;
                if (ch >= '0' && ch <= '9') {
                    digit = ch - '0';
                } else if (base == 16 && ch >= 'a' && ch <= 'f') {
                    digit = 10 + (ch - 'a');
                } else {
                    return std::nullopt;
                }
                value = (value * static_cast<std::uint32_t>(base)) +
                        static_cast<std::uint32_t>(digit);
                if (value > 0xFF) {
                    // No DirectInput keyboard scancode is above 0xFF -
                    // anything larger is a mistake, not an exotic key.
                    return std::nullopt;
                }
            }
            return value;
        }
    }

    std::optional<std::uint32_t> ToScancode(const std::string& a_text)
    {
        const auto normalized = Normalize(a_text);
        if (normalized.empty()) {
            return std::nullopt;
        }

        // A bare digit is ambiguous and the two readings do NOT agree:
        // "2" as a key name is the top-row 2 (0x03), while "2" read as a
        // number is 0x02 (the top-row 1). The name table is checked first,
        // so a digit always means the key printed on it - consistent with
        // every other single-character key ("A"). Callers that hold a real
        // scancode (the legacy numeric config field) must not route it
        // through here; they already have the number.
        for (const auto& entry : kTable) {
            if (normalized == Normalize(entry.configName)) {
                return entry.code;
            }
        }

        for (const auto& alias : kAliases) {
            if (normalized == alias.normalized) {
                return alias.code;
            }
        }

        return ParseNumber(normalized);
    }

    std::string ToName(std::uint32_t a_scancode)
    {
        for (const auto& entry : kTable) {
            if (entry.code == a_scancode) {
                return entry.displayName;
            }
        }
        return {};
    }

    std::string ToConfigName(std::uint32_t a_scancode)
    {
        for (const auto& entry : kTable) {
            if (entry.code == a_scancode) {
                return entry.configName;
            }
        }
        return {};
    }

    std::vector<std::string> AllConfigNames()
    {
        std::vector<std::string> names;
        names.reserve(sizeof(kTable) / sizeof(kTable[0]));
        for (const auto& entry : kTable) {
            names.emplace_back(entry.configName);
        }
        return names;
    }

    BrowserKeys ToBrowserKeys(std::uint32_t a_scancode)
    {
        // DIK scancode -> virtual-key value, which is what the page's
        // KeyboardEvent.keyCode carries. Letters, digits and punctuation
        // follow the US layout, like the names in the table above.
        struct Row { std::uint32_t dik; int vk; int numpadVk; };
        static constexpr Row kRows[] = {
            { 0x01, 27, 0 }, { 0x3B, 112, 0 }, { 0x3C, 113, 0 }, { 0x3D, 114, 0 },
            { 0x3E, 115, 0 }, { 0x3F, 116, 0 }, { 0x40, 117, 0 }, { 0x41, 118, 0 },
            { 0x42, 119, 0 }, { 0x43, 120, 0 }, { 0x44, 121, 0 }, { 0x57, 122, 0 },
            { 0x58, 123, 0 }, { 0x29, 192, 0 },
            { 0x02, 49, 0 }, { 0x03, 50, 0 }, { 0x04, 51, 0 }, { 0x05, 52, 0 },
            { 0x06, 53, 0 }, { 0x07, 54, 0 }, { 0x08, 55, 0 }, { 0x09, 56, 0 },
            { 0x0A, 57, 0 }, { 0x0B, 48, 0 }, { 0x0C, 189, 0 }, { 0x0D, 187, 0 },
            { 0x0E, 8, 0 }, { 0x0F, 9, 0 },
            { 0x10, 81, 0 }, { 0x11, 87, 0 }, { 0x12, 69, 0 }, { 0x13, 82, 0 },
            { 0x14, 84, 0 }, { 0x15, 89, 0 }, { 0x16, 85, 0 }, { 0x17, 73, 0 },
            { 0x18, 79, 0 }, { 0x19, 80, 0 }, { 0x1A, 219, 0 }, { 0x1B, 221, 0 },
            { 0x1C, 13, 0 }, { 0x1D, 17, 0 },
            { 0x1E, 65, 0 }, { 0x1F, 83, 0 }, { 0x20, 68, 0 }, { 0x21, 70, 0 },
            { 0x22, 71, 0 }, { 0x23, 72, 0 }, { 0x24, 74, 0 }, { 0x25, 75, 0 },
            { 0x26, 76, 0 }, { 0x27, 186, 0 }, { 0x28, 222, 0 }, { 0x2B, 220, 0 },
            { 0x2A, 16, 0 },
            { 0x2C, 90, 0 }, { 0x2D, 88, 0 }, { 0x2E, 67, 0 }, { 0x2F, 86, 0 },
            { 0x30, 66, 0 }, { 0x31, 78, 0 }, { 0x32, 77, 0 }, { 0x33, 188, 0 },
            { 0x34, 190, 0 }, { 0x35, 191, 0 }, { 0x36, 16, 0 },
            { 0x38, 18, 0 }, { 0x39, 32, 0 }, { 0x3A, 20, 0 }, { 0x45, 144, 0 },
            { 0x46, 145, 0 }, { 0x9D, 17, 0 }, { 0xB8, 18, 0 },
            { 0xC7, 36, 0 }, { 0xCF, 35, 0 }, { 0xC9, 33, 0 }, { 0xD1, 34, 0 },
            { 0xD2, 45, 0 }, { 0xD3, 46, 0 }, { 0xC8, 38, 0 }, { 0xD0, 40, 0 },
            { 0xCB, 37, 0 }, { 0xCD, 39, 0 },
            // Numpad: NumLock on gives VK_NUMPADn, off gives the navigation key.
            { 0x52, 96, 45 }, { 0x4F, 97, 35 }, { 0x50, 98, 40 }, { 0x51, 99, 34 },
            { 0x4B, 100, 37 }, { 0x4C, 101, 12 }, { 0x4D, 102, 39 }, { 0x47, 103, 36 },
            { 0x48, 104, 38 }, { 0x49, 105, 33 }, { 0x4E, 107, 0 }, { 0x4A, 109, 0 },
            { 0x37, 106, 0 }, { 0xB5, 111, 0 }, { 0x53, 110, 46 }, { 0x9C, 0, 13 },
        };
        BrowserKeys out;
        for (const auto& row : kRows) {
            if (row.dik == a_scancode) {
                if (row.vk != 0) {
                    out.keyCodes.push_back(row.vk);
                }
                if (row.numpadVk != 0) {
                    out.numpadKeyCodes.push_back(row.numpadVk);
                }
                break;
            }
        }
        return out;
    }
}
