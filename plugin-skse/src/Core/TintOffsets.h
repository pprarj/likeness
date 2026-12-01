#pragma once

// Where the player's tint list lives inside PlayerCharacter, by game runtime
// (D106). Pure logic, no engine headers, so the choice is testable offline.
//
// The CommonLib pinned here (v6.7.1) reads the list at the AE offsets for every
// AE build, but game 1.7.99 moved it 8 bytes further: in 1.7.104 the engine's
// own GetNumTints / GetTintMask (Address Library ids 40700 / 40698) read the
// array at 0xB20 and its size at 0xB30. The CommonLib getter then takes the
// size for the overlay pointer and the caller crashes on it.
//
//   runtime            tint list   overlay list pointer
//   SE (< 1.6.629)     0xB10       0xB28
//   AE 1.6.629+        0xB18       0xB30   (same as the CommonLib getter)
//   AE 1.7.99+         0xB20       0xB38
//   VR                 not read (the CommonLib getter returns null there too)

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Likeness::Core::TintOffsets
{
    struct GameVersion
    {
        std::uint16_t major = 0;
        std::uint16_t minor = 0;
        std::uint16_t patch = 0;
    };

    struct Offsets
    {
        std::size_t list = 0;     // BSTArray<TintMask*> tintMasks
        std::size_t overlay = 0;  // BSTArray<TintMask*>* overlayTintMasks
    };

    [[nodiscard]] constexpr bool AtLeast(GameVersion a_version, std::uint16_t a_major,
        std::uint16_t a_minor, std::uint16_t a_patch) noexcept
    {
        if (a_version.major != a_major) {
            return a_version.major > a_major;
        }
        if (a_version.minor != a_minor) {
            return a_version.minor > a_minor;
        }
        return a_version.patch >= a_patch;
    }

    [[nodiscard]] constexpr std::optional<Offsets> For(GameVersion a_version, bool a_isVR) noexcept
    {
        if (a_isVR) {
            return std::nullopt;
        }
        if (!AtLeast(a_version, 1, 6, 629)) {
            return Offsets{ 0xB10, 0xB28 };
        }
        if (!AtLeast(a_version, 1, 7, 99)) {
            return Offsets{ 0xB18, 0xB30 };
        }
        return Offsets{ 0xB20, 0xB38 };
    }

    // The overlay slot holds a heap pointer or null. A small number there (the
    // 1.7.104 crash read the list size, 33) means the layout guess is wrong:
    // the caller then keeps to the base list instead of dereferencing it.
    // Bounds: the lowest 64 KB are never mapped on Windows; user-mode
    // addresses end at 0x7FFFFFFFFFFF.
    inline constexpr std::uintptr_t kLowestPointer = 0x10000;
    inline constexpr std::uintptr_t kHighestPointer = 0x7FFFFFFFFFFF;

    [[nodiscard]] constexpr bool LooksLikePointer(std::uintptr_t a_value) noexcept
    {
        return a_value >= kLowestPointer && a_value <= kHighestPointer && (a_value % 8) == 0;
    }
}
