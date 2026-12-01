#include "PlayerTints.h"

#include "TintOffsets.h"

#include <atomic>
#include <cstdint>

namespace Likeness::Core::PlayerTints
{
    namespace
    {
        // REL::Module::get().version() - REL/Module.h:208; major/minor/patch -
        // REL/Version.h:78-80. IsVR() - REL/Module.h:263.
        std::optional<TintOffsets::Offsets> CurrentOffsets()
        {
            const auto version = REL::Module::get().version();
            return TintOffsets::For(
                { version.major(), version.minor(), version.patch() }, REL::Module::IsVR());
        }

        std::atomic_bool g_loggedOffsets{ false };
        std::atomic_bool g_loggedBadOverlay{ false };
    }

    RE::BSTArray<RE::TintMask*>* List(RE::PlayerCharacter* a_player)
    {
        if (!a_player) {
            return nullptr;
        }
        const auto offsets = CurrentOffsets();
        if (!offsets) {
            return nullptr;
        }

        const auto base = reinterpret_cast<std::uintptr_t>(a_player);
        if (!g_loggedOffsets.exchange(true)) {
            const auto version = REL::Module::get().version();
            spdlog::info("[tints] game {}.{}.{}: tint list at 0x{:X}, overlay list pointer at 0x{:X}",
                version.major(), version.minor(), version.patch(), offsets->list, offsets->overlay);
        }

        // BSTArray<TintMask*> tintMasks, then BSTArray<TintMask*>*
        // overlayTintMasks (PlayerCharacter.h:891-892 for the SE layout; the
        // AE and 1.7.99 layouts are the same pair moved by 8 and 16 bytes).
        // Same choice as the CommonLib getter (PlayerCharacter.cpp:173-174).
        const auto overlayValue = *reinterpret_cast<const std::uintptr_t*>(base + offsets->overlay);
        if (overlayValue != 0) {
            if (TintOffsets::LooksLikePointer(overlayValue)) {
                return reinterpret_cast<RE::BSTArray<RE::TintMask*>*>(overlayValue);
            }
            if (!g_loggedBadOverlay.exchange(true)) {
                spdlog::warn(
                    "[tints] the overlay slot at 0x{:X} holds 0x{:X}, not a pointer - "
                    "using the base tint list",
                    offsets->overlay, overlayValue);
            }
        }
        return reinterpret_cast<RE::BSTArray<RE::TintMask*>*>(base + offsets->list);
    }
}
