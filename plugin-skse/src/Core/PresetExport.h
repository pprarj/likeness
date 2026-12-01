#pragma once

// Fase 3 runtime deliverable: exports the player's CURRENT face state as a
// RaceMenu-readable .jslot, through the writer in Core/Jslot.*. This is the
// Tier 1 smoke test (SPEC section 2.1): if the exported preset loads in
// RaceMenu's preset list and reproduces the face, the writer is proven
// end-to-end without depending on the commit/regen gap at all.
//
// Every reference collected here comes from live forms, and the resolvability
// gate (lesson L1) still runs against the installed catalog before anything
// is written - a preset that names a missing head part is never emitted.

#include "Jslot.h"
#include "KeepCurrent.h"

#include <optional>

namespace Likeness::Core::PresetExport
{
    // Every BGSHeadPart and BGSTextureSet form loaded, by form identifier -
    // the resolvability gate's catalog for a preset that may name the
    // character's own parts and head texture.
    [[nodiscard]] Jslot::CatalogIndex BuildInstalledIndex();

    // The player's chargen state as Core/KeepCurrent needs it: race, sex,
    // weight, head parts with their type, hair color, head texture, the 19
    // vanilla morphs, the 4 face presets and the tint layers. Same reads as
    // RunExport. nullopt when there is no player (main menu).
    [[nodiscard]] std::optional<KeepCurrent::ActorFace> ReadPlayerFace();

    // Collects the player's chargen state, validates it against the installed
    // catalog, and writes Data/SKSE/Plugins/CharGen/Presets/Likeness_Export.jslot.
    // Logs generously: every head part, tint and morph written is in the log
    // (the project rules - the log is the only offline diagnostic).
    void RunExport();
}
