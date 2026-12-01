// Offline tests for Core/BenchKeys.h - what a key down does in the input sink
// (D107: the bench keys are off unless "benchKeys" is true, and the overlay
// hotkey is checked before any of them).

#include "Core/BenchKeys.h"

#include <cstdint>
#include <iostream>
#include <string>

namespace
{
    namespace Bench = Likeness::Core::BenchKeys;
    using Action = Bench::Action;

    int g_failures = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    constexpr std::uint32_t kNumpad2 = 0x50;  // the default overlay hotkey

    struct Key
    {
        std::uint32_t scancode;
        Action        action;
        const char*   name;
    };

    constexpr Key kBenchKeys[] = {
        { 0x37, Action::kSpikeBodyMorph, "Numpad *" },
        { 0x4A, Action::kSpikeUpdateMorphs, "Numpad -" },
        { 0x4E, Action::kCatalogDump, "Numpad +" },
        { 0x47, Action::kRegenWriteOnly, "Numpad 7" },
        { 0x48, Action::kRegenSkeeCommit, "Numpad 8" },
        { 0x49, Action::kRegenLoad3D, "Numpad 9" },
        { 0x52, Action::kPresetExport, "Numpad 0" },
        { 0x4F, Action::kApplySpec, "Numpad 1" },
    };

    // Compile-time: the default is the shipped behavior.
    static_assert(Bench::Route(0x4A, kNumpad2, false) == Action::kNone);
    static_assert(Bench::Route(kNumpad2, kNumpad2, false) == Action::kOverlay);
}

int main()
{
    std::cout << "bench_keys_tests\n";

    // [1] Bench off (the shipped config): every bench key does nothing.
    for (const auto& key : kBenchKeys) {
        Check(Bench::Route(key.scancode, kNumpad2, false) == Action::kNone,
            std::string("[1] bench off: ") + key.name + " does nothing");
    }

    // [2] Bench off: the overlay hotkey still acts.
    Check(Bench::Route(kNumpad2, kNumpad2, false) == Action::kOverlay,
        "[2] bench off: the overlay hotkey (Numpad 2) opens/closes the panel");

    // [3] Bench on: each key reaches its own action; the scancodes are the
    // ones the old phases documented.
    for (const auto& key : kBenchKeys) {
        Check(Bench::Route(key.scancode, kNumpad2, true) == key.action,
            std::string("[3] bench on: ") + key.name + " reaches its bench action");
        Check(Bench::IsBenchKey(key.scancode),
            std::string("[3] ") + key.name + " is a bench key");
    }

    // [4] The overlay hotkey on a bench key: the overlay wins, bench on or off.
    for (const auto& key : kBenchKeys) {
        Check(Bench::Route(key.scancode, key.scancode, true) == Action::kOverlay,
            std::string("[4] overlay hotkey on ") + key.name + ", bench on: the overlay wins");
        Check(Bench::Route(key.scancode, key.scancode, false) == Action::kOverlay,
            std::string("[4] overlay hotkey on ") + key.name + ", bench off: the overlay acts");
    }
    // ...and the other bench keys keep their action with the hotkey moved there.
    Check(Bench::Route(0x52, 0x4F, true) == Action::kPresetExport,
        "[4] overlay hotkey on Numpad 1: Numpad 0 is still the export with the bench on");

    // [5] Keys that are neither: nothing, bench on or off.
    for (const std::uint32_t scancode : { 0x01u, 0x02u, 0x3Eu, 0x4Bu, 0x4Cu, 0x4Du, 0x51u, 0x53u, 0x9Cu, 0xB5u }) {
        Check(!Bench::IsBenchKey(scancode) && Bench::Route(scancode, kNumpad2, true) == Action::kNone &&
                  Bench::Route(scancode, kNumpad2, false) == Action::kNone,
            "[5] scancode " + std::to_string(scancode) + " is no bench key and does nothing");
    }
    Check(!Bench::IsBenchKey(kNumpad2), "[5] Numpad 2 is not a bench key");

    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES: " + std::to_string(g_failures)) << "\n";
    return g_failures == 0 ? 0 : 1;
}
