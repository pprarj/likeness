#pragma once

// The player's live tint list, read at the offset of the running game (D106).
// Replaces PlayerCharacter::GetTintList() from the pinned CommonLib, which
// misses the 8-byte move of game 1.7.99 (see Core/TintOffsets.h). Same answer
// as the CommonLib getter on SE and on AE before 1.7.99: the overlay list when
// the game has one, else the base list.

namespace Likeness::Core::PlayerTints
{
    // nullptr when there is no player or the runtime is VR.
    [[nodiscard]] RE::BSTArray<RE::TintMask*>* List(RE::PlayerCharacter* a_player);
}
