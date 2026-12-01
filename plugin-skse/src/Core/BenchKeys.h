#pragma once

// BenchKeys.h
// Likeness
//
// Which action a keyboard key down asks for in the input sink: the overlay
// hotkey, one of the internal test-bench keys of the early phases (spikes,
// catalog re-dump, regen bench, export, applier), or nothing.
//
// The bench keys write to the player's face and save files outside the panel,
// so they are OFF unless "benchKeys": true is set in Likeness.jsonc. The
// overlay hotkey is checked first: a player who picks one of these keys for
// the panel gets the panel, never the bench (D107).
//
// Pure (no game types) so tests/bench_keys_test.cpp can drive it offline.

#include <cstdint>

namespace Likeness::Core::BenchKeys
{
    // DirectInput keyboard scancodes of the bench keys. Each one was picked in
    // its phase for being rarely bound by default; none was checked against
    // the binds of a real modlist.
    inline constexpr std::uint32_t kSpikeBodyMorph    = 0x37;  // Numpad Multiply - BodyMorph spike (c4)
    inline constexpr std::uint32_t kSpikeUpdateMorphs = 0x4A;  // Numpad Subtract - writes the player's jaw morph
    inline constexpr std::uint32_t kCatalogDump       = 0x4E;  // Numpad Plus - catalog re-dump (Fase 1)
    inline constexpr std::uint32_t kRegenWriteOnly    = 0x47;  // Numpad 7 - regen bench (a)
    inline constexpr std::uint32_t kRegenSkeeCommit   = 0x48;  // Numpad 8 - regen bench (f)
    inline constexpr std::uint32_t kRegenLoad3D       = 0x49;  // Numpad 9 - regen bench (g), Load3D
    inline constexpr std::uint32_t kPresetExport      = 0x52;  // Numpad 0 - .jslot export (Fase 3)
    inline constexpr std::uint32_t kApplySpec         = 0x4F;  // Numpad 1 - applier (Fase 5)

    enum class Action
    {
        kNone,
        kOverlay,
        kSpikeBodyMorph,
        kSpikeUpdateMorphs,
        kCatalogDump,
        kRegenWriteOnly,
        kRegenSkeeCommit,
        kRegenLoad3D,
        kPresetExport,
        kApplySpec,
    };

    // The bench action a scancode maps to, or kNone if it is not a bench key.
    [[nodiscard]] constexpr Action BenchActionFor(std::uint32_t a_scancode) noexcept
    {
        switch (a_scancode) {
        case kSpikeBodyMorph:    return Action::kSpikeBodyMorph;
        case kSpikeUpdateMorphs: return Action::kSpikeUpdateMorphs;
        case kCatalogDump:       return Action::kCatalogDump;
        case kRegenWriteOnly:    return Action::kRegenWriteOnly;
        case kRegenSkeeCommit:   return Action::kRegenSkeeCommit;
        case kRegenLoad3D:       return Action::kRegenLoad3D;
        case kPresetExport:      return Action::kPresetExport;
        case kApplySpec:         return Action::kApplySpec;
        default:                 return Action::kNone;
        }
    }

    [[nodiscard]] constexpr bool IsBenchKey(std::uint32_t a_scancode) noexcept
    {
        return BenchActionFor(a_scancode) != Action::kNone;
    }

    // What a key down does. The overlay hotkey wins over every bench key;
    // with the bench off, a bench key does nothing at all.
    [[nodiscard]] constexpr Action Route(
        std::uint32_t a_scancode, std::uint32_t a_overlayScancode, bool a_benchEnabled) noexcept
    {
        if (a_scancode == a_overlayScancode) {
            return Action::kOverlay;
        }
        if (!a_benchEnabled) {
            return Action::kNone;
        }
        return BenchActionFor(a_scancode);
    }
}
