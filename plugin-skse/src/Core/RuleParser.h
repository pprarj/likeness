#pragma once

// Fase 7 - deterministic rule-based parser: free-text description -> spec.
//
// The default parser mode. No LLM, no network, no randomness: fixed lexicons
// (colors, sex, weight, shape phrases, makeup, marks - design content, same
// class as D009.7) plus part keywords taken EXCLUSIVELY from the
// catalog-derived vocabulary (ParserVocab) found in the text. A word that is
// not in the installed catalog never becomes a part keyword - the rule that
// T007/T008 proved (lesson recorded in STATUS 2026-08-09).
//
// Output is a spec JSON per the attribute spec, consumed by the same
// resolver path as the file/overlay spec. Pure logic, no engine includes.

#include "ParserVocab.h"

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::RuleParser
{
    using Json = nlohmann::json;

    struct Result
    {
        Json spec;  // "spec": 1 object, ready for AttrSpec::Spec::Parse

        // What the parser understood and what it ignored - shown in the UI
        // and logged; NOT part of the spec JSON.
        std::vector<std::string> notes;
    };

    // K10b E2: true when the text has a weight word that names the body -
    // not one inside a feature phrase ("thin lips", "heavy eyeliner"). The
    // llm identity sanitizer asks this before it lets identity.weight
    // through, so both parsers agree on what a weight word is.
    [[nodiscard]] bool HasBodyWeightWord(const std::string& a_text);

    // K10h (D109): the age the text names, as identity.age ("young",
    // "middle", "weathered", "old"), or nullopt. First age word wins. Both
    // parsers use it (the llm identity sanitizer keeps identity.age only
    // when this finds one).
    [[nodiscard]] std::optional<std::string> AgeFromText(const std::string& a_text);

    [[nodiscard]] Result Parse(const std::string& a_description,
                               const ParserVocab::Vocabulary& a_vocab);
}
