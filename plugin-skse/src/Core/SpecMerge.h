#pragma once

// Fase 8 - delta merge: iterating a spec by short adjustment phrases
// ("stronger jaw", "even longer hair") instead of retyping the whole
// description. The attribute spec, section 5 is the contract this
// implements - read it before changing the policy below.
//
// The delta text goes through the SAME parser (RuleParser or LlmCore,
// Fase 7) as a full description, producing an ordinary spec fragment; this
// module merges that fragment onto the CURRENT spec. Pure logic, no engine
// includes - compiles in the offline test harness.

#include <nlohmann/json.hpp>

namespace Likeness::SpecMerge
{
    using Json = nlohmann::json;

    // Merges a_delta onto a_base per the policy in ATTRIBUTE_SPEC.md 5:
    //   - identity.*, colors.hair, colors.skin: delta overrides base when
    //     the key is present in the delta.
    //   - shape.axes.*, shape.descriptors.*: delta value ADDS to the base
    //     value (0 if absent), clamped to [-1, 1] - refinement phrases
    //     ("even stronger jaw") accumulate rather than reset.
    //   - parts.*.keywords, marks.warpaint.keywords: UNION of base and
    //     delta keywords, base order first, deduplicated - a later phrase
    //     adds qualifiers instead of discarding earlier ones.
    //   - makeup.<category>, marks.freckles, marks.dirt, marks.warpaint:
    //     delta REPLACES the whole category object when present (color and
    //     intensity are normally stated together); a category present only
    //     in base is preserved untouched.
    //   - "spec" version: kept from base (defaults to 1 if base lacks it).
    //   - any other top-level key present only in the delta is adopted
    //     as-is (never silently dropped, per the project's "never invent,
    //     never discard" discipline).
    // Neither input is mutated; the inputs do not need to be well-formed
    // per AttrSpec (this is a JSON-shape merge, not spec validation - the
    // tolerant AttrSpec::Spec::Parse runs on the RESULT downstream, same as
    // every other spec source).
    [[nodiscard]] Json Merge(const Json& a_base, const Json& a_delta);
}
