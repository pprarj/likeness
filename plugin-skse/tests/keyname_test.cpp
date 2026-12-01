// Offline unit tests for Core/KeyNames - the DirectInput scancode <-> key
// name table behind the "overlayHotkey" config setting.
//
// Why these are worth having: a wrong scancode in the table does not crash
// and does not log anything odd. It binds the overlay to a key the player
// did not ask for, and the only way to notice is to be in game, in
// RaceMenu, pressing a key that does nothing. These tests are the offline
// substitute for that round.

#include "Core/KeyNames.h"

#include <iostream>
#include <set>
#include <string>

namespace
{
    int g_failures = 0;
    int g_checks   = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        ++g_checks;
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    void CheckCode(const std::string& a_text, std::uint32_t a_expected)
    {
        const auto got = Likeness::KeyNames::ToScancode(a_text);
        Check(got.has_value() && *got == a_expected,
            "\"" + a_text + "\" -> 0x" +
                [&] {
                    const char* digits = "0123456789ABCDEF";
                    std::string out;
                    out.push_back(digits[(a_expected >> 4) & 0xF]);
                    out.push_back(digits[a_expected & 0xF]);
                    return out;
                }());
    }
}

int main()
{
    using namespace Likeness::KeyNames;

    // ------------------------------------------------ known scancodes
    // Spot-checked against the DirectInput DIK_* set. These are the ones a
    // wrong value would be least obvious on: the numpad block is NOT in
    // digit order, and the navigation block lives in the extended range.
    std::cout << "[1] canonical names resolve to the right DirectInput code\n";
    CheckCode("Numpad2", 0x50);   // the shipped default
    CheckCode("Numpad1", 0x4F);
    CheckCode("Numpad0", 0x52);
    CheckCode("Numpad7", 0x47);
    CheckCode("NumpadPlus", 0x4E);
    CheckCode("NumpadMultiply", 0x37);
    CheckCode("F10", 0x44);
    CheckCode("F1", 0x3B);
    CheckCode("F11", 0x57);       // NOT adjacent to F10
    CheckCode("F12", 0x58);
    CheckCode("Home", 0xC7);      // extended range
    CheckCode("End", 0xCF);
    CheckCode("PageUp", 0xC9);
    CheckCode("PageDown", 0xD1);
    CheckCode("Delete", 0xD3);
    CheckCode("UpArrow", 0xC8);
    CheckCode("LeftShift", 0x2A);
    CheckCode("RightControl", 0x9D);
    CheckCode("Space", 0x39);
    CheckCode("Tilde", 0x29);
    CheckCode("A", 0x1E);
    CheckCode("Z", 0x2C);

    // ------------------------------------------------------ normalization
    std::cout << "[2] spelling is forgiving: case, spaces, underscores, dashes\n";
    CheckCode("numpad2", 0x50);
    CheckCode("NUMPAD2", 0x50);
    CheckCode("Numpad 2", 0x50);
    CheckCode("numpad_2", 0x50);
    CheckCode("Left Shift", 0x2A);
    CheckCode("left_shift", 0x2A);
    CheckCode("left-shift", 0x2A);
    CheckCode("f10", 0x44);
    CheckCode("  Home  ", 0xC7);

    // ------------------------------------------------------------ aliases
    std::cout << "[3] common aliases resolve\n";
    CheckCode("esc", 0x01);
    CheckCode("return", 0x1C);
    CheckCode("pgdn", 0xD1);
    CheckCode("del", 0xD3);
    CheckCode("up", 0xC8);
    CheckCode("shift", 0x2A);
    CheckCode("ctrl", 0x1D);
    CheckCode("num5", 0x4C);
    CheckCode("numpadstar", 0x37);

    // ------------------------------------------------------------ numbers
    // The pre-1.2 config field was a bare number, and "overlayHotkey" still
    // accepts one so an existing setting can be pasted across unchanged.
    std::cout << "[4] raw numbers still parse (decimal and hex)\n";
    CheckCode("80", 0x50);
    CheckCode("0x50", 0x50);
    CheckCode("0X50", 0x50);
    CheckCode("199", 0xC7);
    CheckCode("0xc7", 0xC7);

    std::cout << "[5] a digit means the KEY, not the scancode\n";
    // "2" is the top-row 2 key (0x03), not scancode 2 (which is the 1 key).
    // Documented ambiguity - the name table is checked before the number
    // parser, so single characters behave like every other key name.
    CheckCode("2", 0x03);
    CheckCode("1", 0x02);
    CheckCode("0", 0x0B);

    // ------------------------------------------------------------ rejects
    std::cout << "[6] garbage is rejected, never silently bound to 0\n";
    Check(!ToScancode("").has_value(), "empty string rejected");
    Check(!ToScancode("   ").has_value(), "whitespace-only rejected");
    Check(!ToScancode("Numpad99").has_value(), "nonexistent key rejected");
    Check(!ToScancode("F13").has_value(), "F13 rejected (not a DIK key)");
    Check(!ToScancode("80abc").has_value(), "partially numeric rejected");
    Check(!ToScancode("0x1FF").has_value(), "out-of-range number rejected");
    Check(!ToScancode("999").has_value(), "decimal above 0xFF rejected");
    Check(!ToScancode("PrintScreen").has_value(),
        "deliberately omitted key rejected by name (still bindable by number)");

    // -------------------------------------------------------- round trip
    std::cout << "[7] every canonical name round-trips through the table\n";
    {
        bool allRoundTrip = true;
        for (const auto& name : AllConfigNames()) {
            const auto code = ToScancode(name);
            if (!code) {
                std::cout << "        no scancode for \"" << name << "\"\n";
                allRoundTrip = false;
                continue;
            }
            if (ToConfigName(*code) != name) {
                std::cout << "        \"" << name << "\" came back as \""
                          << ToConfigName(*code) << "\"\n";
                allRoundTrip = false;
            }
        }
        Check(allRoundTrip, "name -> scancode -> name is stable for the whole table");
    }

    std::cout << "[8] no duplicate scancodes and no duplicate names\n";
    {
        std::set<std::uint32_t> codes;
        std::set<std::string>   names;
        bool                    uniqueCodes = true;
        bool                    uniqueNames = true;
        for (const auto& name : AllConfigNames()) {
            if (!names.insert(name).second) {
                std::cout << "        duplicate name: \"" << name << "\"\n";
                uniqueNames = false;
            }
            const auto code = ToScancode(name);
            if (code && !codes.insert(*code).second) {
                std::cout << "        duplicate scancode for \"" << name << "\"\n";
                uniqueCodes = false;
            }
        }
        Check(uniqueNames, "no two entries share a config name");
        Check(uniqueCodes, "no two entries share a scancode");
        Check(names.size() >= 95, "the table is actually populated");
    }

    // ------------------------------------------------------- display name
    std::cout << "[9] display names are the spaced form, unknown codes are empty\n";
    Check(ToName(0x50) == "Numpad 2", "0x50 displays as \"Numpad 2\"");
    Check(ToName(0x44) == "F10", "0x44 displays as \"F10\"");
    Check(ToName(0x2A) == "Left Shift", "0x2A displays as \"Left Shift\"");
    Check(ToName(0xFE).empty(), "unmapped code returns empty, caller decides");
    Check(ToConfigName(0x2A) == "LeftShift", "config spelling has no space");
    Check(ToConfigName(0xFE).empty(), "unmapped code has no config spelling");

    // ---------------------------------------------------- browser keyCodes
    std::cout << "[10] the page's keyCode for the hotkey (it closes the panel)\n";
    {
        using Likeness::KeyNames::ToBrowserKeys;
        const auto numpad2 = ToBrowserKeys(0x50);
        Check(numpad2.keyCodes == std::vector<int>{ 98 }, "Numpad 2 -> keyCode 98 (NumLock on)");
        Check(numpad2.numpadKeyCodes == std::vector<int>{ 40 }, "Numpad 2 -> 40 on the numpad (NumLock off)");
        Check(ToBrowserKeys(0x44).keyCodes == std::vector<int>{ 121 }, "F10 -> 121");
        Check(ToBrowserKeys(0x25).keyCodes == std::vector<int>{ 75 }, "K -> 75");
        Check(ToBrowserKeys(0xC7).keyCodes == std::vector<int>{ 36 }, "Home -> 36");
        Check(ToBrowserKeys(0xC7).numpadKeyCodes.empty(), "Home is not a numpad key");
        Check(ToBrowserKeys(0x9C).keyCodes.empty() &&
                  ToBrowserKeys(0x9C).numpadKeyCodes == std::vector<int>{ 13 },
            "Numpad Enter only on the numpad (13), never the main Enter");
        Check(ToBrowserKeys(0xFE).keyCodes.empty(), "unmapped code has no keyCode");
        bool everyNamedKeyMapped = true;
        for (const auto& name : AllConfigNames()) {
            const auto code = ToScancode(name);
            const auto keys = code ? ToBrowserKeys(*code) : Likeness::KeyNames::BrowserKeys{};
            if (keys.keyCodes.empty() && keys.numpadKeyCodes.empty()) {
                std::cout << "        no keyCode for \"" << name << "\"\n";
                everyNamedKeyMapped = false;
            }
        }
        Check(everyNamedKeyMapped, "every key of the name table has a keyCode");
    }

    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES") << " ("
              << (g_checks - g_failures) << "/" << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}
