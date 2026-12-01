#pragma once

// Fase 5 - the definitive applier (the design spec).
//
// Path selection per SPEC 2.1: the live path (Tier 2) depends on the
// commit/regen gap, which the Fase 2 bench left unresolved (the remaining
// avenue is the FaceGenApplyMorph address - VERIFY V011). So the applier
// ships on the PROVEN path: spec file -> live catalog -> deterministic
// resolver -> .jslot preset the player loads from RaceMenu's preset list
// (Tier 1, proven end to end by T005). The live path stays behind a
// compile-time flag, OFF, documented - not hidden.
//
// Fase 6 split the pipeline so the Prisma UI overlay can drive it: the
// hotkey path reads the spec file; the overlay sends the spec text over the
// bridge. Both share ApplySpecJson, which returns a UI-ready JSON payload
// (consumed by PrismaUI/views/Likeness/index.html - LikenessOnResult).

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Likeness::Core::Applier
{
    // Runs the whole pipeline on a spec JSON text: parse -> live catalog ->
    // resolver -> resolvability gate -> write Likeness_Resolved.jslot into
    // RaceMenu's preset folder - or Likeness_Resolved_2 .. _99 when that name
    // is a preset that is not from this menu session (D135). Logs every
    // category generously (the project rules section 9) - the log is the only
    // offline diagnostic for what the resolver chose and why. Never throws;
    // the returned string is the JSON payload for the overlay ({ok, stage,
    // message, preset, presetPath, ...} - see the view); "preset" is the name
    // actually written.
    [[nodiscard]] std::string ApplySpecJson(const std::string& a_specJson);

    // Same pipeline as a PASSAGE file under the first FREE name of
    // a_candidates (Core/PresetLifetime::ChooseFree, D135): the plugin API's
    // ring (PresetLifetime::RingCandidates). None free: nothing is written,
    // the payload is {ok:false, stage:"name"}. Like Likeness_Resolved it is
    // deleted when RaceMenu closes (D111).
    [[nodiscard]] std::string ApplySpecJsonPassage(const std::string& a_specJson,
                                                    const std::vector<std::string>& a_candidates);

    // The same two pipelines, but first reading the character's RaceMenu
    // extended sliders (Core/ActorSliders) so the ones the description does
    // not move stay as they are. The read is asynchronous: a_done gets the
    // payload on the game thread, after the read (or its timeout - then the
    // payload is the sliders-described-only one, as the sync calls give).
    // Game thread only. What the panel's Generate and Save as call.
    // Generate writes the passage file Likeness_Resolved (or the next free
    // Likeness_Resolved_N, D135). Save as writes a
    // PLAYER preset under the sanitized a_presetName, never deleted by
    // Likeness; when that name already exists and a_overwrite is false,
    // nothing is written and the payload is {ok:false, stage:"exists",
    // name} so the page can ask the player (D111).
    void ApplySpecJsonAsync(const std::string& a_specJson,
                            std::function<void(std::string)> a_done);
    void ApplySpecJsonNamedAsync(const std::string& a_specJson,
                                 const std::string& a_presetName,
                                 bool a_overwrite,
                                 std::function<void(std::string)> a_done);

    // RaceSexMenu closed: deletes the passage presets written since it last
    // closed, each only while its size and time are still the ones Likeness
    // wrote (a file saved over from RaceMenu stays), and logs the count.
    void DeletePassagePresets();

    // Hotkey path (Numpad 1): reads Data/SKSE/Plugins/Likeness_Spec.json and
    // delegates to ApplySpecJson, discarding the payload (the log carries
    // everything the hotkey path needs).
    void RunApplySpec();

    // Raw text of the spec file, if it exists and is readable. The overlay
    // sends it to the view on open so the author edits the same spec the
    // hotkey path uses.
    [[nodiscard]] std::optional<std::string> ReadSpecFileText();
}
