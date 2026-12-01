#pragma once

// The JSON the panel (and the plugin API) read after a resolve: the resolved
// face as data. Pure logic, no engine includes - the offline tests check the
// exact keys. Applier adds the write-stage fields (ok, stage, message,
// presetPath, bytes) on top.

#include "Resolver.h"

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::ResultPayload
{
    using Json = nlohmann::json;

    // Label the panel shows for a marked morph; empty when it carries no mark.
    // "estimated" = matched by name tokens, "at limit" = saturated.
    [[nodiscard]] std::string MorphLabel(const Resolver::ResolvedCustomMorph& a_morph);

    // race, sex, weight, parts (with candidates and chosen index), hairColor,
    // morphs, customMorphs (with the K5 marks), tints, specWarnings, notes,
    // rnamWarnings, unresolved.
    [[nodiscard]] Json FromFace(const Resolver::ResolvedFace& a_face,
        const std::vector<std::string>& a_specWarnings,
        const std::vector<std::string>& a_rnamWarnings);
}
