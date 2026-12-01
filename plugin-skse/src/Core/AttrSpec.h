#pragma once

// The attribute spec: the JSON contract between the parser (Fase 7, the only
// LLM component) and the deterministic resolver (Core/Resolver.*).
// Full contract documentation: the attribute spec.
//
// Pure logic, no engine includes - compiles in the offline test harness.

#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::AttrSpec
{
    using Json = nlohmann::json;

    struct PartRequest
    {
        std::vector<std::string> keywords;

        // Appended (K7 E3): "next match" choice. Index among the ranked
        // candidates that scored (0 = the best, wraps). Absent = the best.
        std::optional<int> pick;

        // Appended (K10b E1): "no scars" / "clean shaven". The catalog's
        // blank variant (the option that shows nothing) is put in the slot
        // for the result's race and sex; the character's own part is not
        // kept. A schema sign apart from `keywords` because SpecMerge only
        // ever unions keywords, so a "clear" could never be said with them.
        bool remove{ false };

        // Appended (K10q, D133): "with a scar" / "with a beard" with no
        // style word. Asks for a part of the slot that shows (any non-blank
        // one for the race and sex); only for scar and facial_hair.
        bool show{ false };
    };

    struct TintRequest
    {
        std::optional<std::string> color;      // named color or "#RRGGBB"
        double                     intensity{ 0.0 };  // 0..1 -> alpha byte
        std::vector<std::string>   keywords;   // warpaint pattern words
    };

    struct Spec
    {
        int specVersion{ 1 };

        std::optional<std::string> race;
        std::optional<std::string> sex;     // "male" | "female"
        std::optional<double>      weight;  // 0..100

        // shape - see the attribute spec 2.2/2.3. std::map keeps the
        // iteration order deterministic (sorted by key).
        std::map<std::string, double> axes;
        std::map<std::string, double> descriptors;

        // parts - hair / eyes / brows / scar / facial_hair
        std::map<std::string, PartRequest> parts;

        std::optional<std::string> hairColor;
        std::optional<std::string> skinColor;

        // makeup - lips / cheeks / eyeliner / eyesocket_upper / eyesocket_lower
        std::map<std::string, TintRequest> makeup;
        // marks - freckles / dirt / warpaint
        std::map<std::string, TintRequest> marks;

        // Non-fatal oddities found while parsing (unknown top-level keys,
        // wrong value types). The resolver forwards them into its notes.
        // Top-level "base": "current" (the default) keeps the character's
        // own face for everything the spec leaves out (Core/KeepCurrent);
        // "new" starts from the race defaults instead - what Random emits.
        bool newFace{ false };

        std::vector<std::string> parseWarnings;

        // Appended (K10b E3): description words the parser could not match
        // to anything (a catalog name, a color, a shape phrase...). Shown as
        // one line in the panel result; never changes what is generated.
        std::vector<std::string> unmatched;

        // Appended (K10h, D109): identity.age - "young" | "middle" |
        // "weathered" | "old". Chooses the race's Complexion (face texture
        // set) by its detail map; absent = the character's complexion stays.
        std::optional<std::string> age;

        // Tolerant parse: values are clamped, never rejected; unknown keys
        // are collected as warnings. Throws only on non-object input.
        static Spec Parse(const Json& a_root);
    };
}
