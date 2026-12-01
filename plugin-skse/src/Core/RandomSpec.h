#pragma once

// "Random preset" feature (idea from Nexus feedback, 2026-08-11): a spec
// generator that needs no text input at all. Sits parallel to RuleParser -
// same output shape (a spec JSON + human-readable notes), same contract
// with the resolver - but instead of matching words in a description, it
// SAMPLES from the pools the resolver itself already understands (catalog
// content - head parts filtered by type+sex the same way the resolver's own
// candidate pool is built, D040 - plus the named-color/skin-tone/descriptor
// tables exposed by Core/Resolver). This keeps Core/Resolver.cpp's own "no
// randomness" rule intact (the attribute spec 4): the resolver never
// grows a random branch, randomness lives entirely upstream, in the spec
// that goes in.
//
// Every choice this module makes is either omitted (falls back to the
// resolver's own deterministic default - always resolvable, never breaks)
// or drawn from a pool the resolver is already known to accept - so a
// generated spec is never WORSE than a default spec, only more varied.
// D040: part keywords are sampled from a REAL installed part of the correct
// (possibly locked) sex, not from a sex-agnostic word list - on a real
// modlist, a sex-agnostic word list missed most of the time for whichever
// sex has less installed content, and the resolver silently fell back to
// the same race-default part over and over (looked like "random" was
// broken - it was drawing dead keywords, not failing to draw at all).
//
// Deterministic given a_seed (unit-tested that way); the runtime caller
// (Core/Parser) seeds from real entropy - see RandomSpec.cpp for why that
// split matches every other pure/runtime module in this project.
//
// Pure logic, no engine includes - compiles in the offline test harness.

#include "CatalogModel.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::RandomSpec
{
    using Json = nlohmann::json;

    // A .jslot preset carries no race/sex of its own (Jslot::WriterChoices
    // has no such field - the .jslot format notes) - RaceMenu just applies
    // whatever head part formIDs the preset lists, blind to whether they
    // were flagged for the actor's current sex. Randomizing identity.sex
    // freely could resolve a spec against the WRONG sex's head parts and
    // hand the player a preset that visibly breaks their character
    // (D039 - reported from the caller's real experience
    // with mismatched presets). When set, these lock identity instead of
    // sampling it - the caller (Core/Parser, which has engine access) fills
    // them from the actor currently open in RaceMenu.
    struct Constraints
    {
        std::optional<bool>        forceFemale;
        std::optional<std::string> forceRaceFormIdentifier;  // catalog formIdentifier
    };

    struct Result
    {
        Json spec;  // "spec": 1 object, ready for AttrSpec::Spec::Parse

        // What was randomized, in the same human-in-the-loop spirit as
        // RuleParser::Result::notes - shown in the UI, not part of the spec.
        std::vector<std::string> notes;
    };

    [[nodiscard]] Result Generate(const CatalogModel::Catalog&   a_catalog,
                                  std::uint64_t                   a_seed,
                                  const Constraints&               a_constraints = {});
}
