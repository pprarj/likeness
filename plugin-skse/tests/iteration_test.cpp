// Offline unit tests for the Fase 8 deliverable: delta merge (SpecMerge)
// and saved-preset name sanitization (PresetNaming). the attribute spec
// section 5 is the merge contract; these tests fix the exact behavior.

#include "Core/AttrSpec.h"
#include "Core/PresetNaming.h"
#include "Core/SpecMerge.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using Json = nlohmann::json;

namespace
{
    int g_failures = 0;
    int g_checks   = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        ++g_checks;
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    template <typename T>
    bool VecContains(const std::vector<T>& a_vec, const T& a_value)
    {
        return std::find(a_vec.begin(), a_vec.end(), a_value) != a_vec.end();
    }
}

int main()
{
    using namespace Likeness;

    // -------------------------------------------------------------- identity
    std::cout << "[1] identity: delta overrides, base keys preserved\n";
    {
        const Json base  = Json::parse(R"({"spec":1,"identity":{"race":"nord","sex":"female","weight":40}})");
        const Json delta = Json::parse(R"({"identity":{"weight":55}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["identity"]["weight"].get<double>() == 55, "weight overridden");
        Check(merged["identity"]["race"] == "nord", "race preserved from base");
        Check(merged["identity"]["sex"] == "female", "sex preserved from base");
    }

    // ------------------------------------------- K10q (D133): show vs remove
    std::cout << "[1b] parts: show and remove take each other back (K10q)\n";
    {
        const Json noScars = Json::parse(R"({"spec":1,"parts":{"scar":{"remove":true}}})");
        const Json aScar   = Json::parse(R"({"parts":{"scar":{"show":true}}})");
        const auto shown   = SpecMerge::Merge(noScars, aScar);
        Check(shown["parts"]["scar"].value("show", false) && !shown["parts"]["scar"].value("remove", true),
            "'no scars' then 'with a scar': show true, remove false");
        const auto removed = SpecMerge::Merge(Json::parse(R"({"spec":1,"parts":{"scar":{"show":true}}})"),
            Json::parse(R"({"parts":{"scar":{"remove":true}}})"));
        Check(removed["parts"]["scar"].value("remove", false) && !removed["parts"]["scar"].value("show", true),
            "'with a scar' then 'no scars': remove true, show false");
        const auto bad = SpecMerge::Merge(noScars, Json::parse(R"({"parts":{"scar":{"show":"yes"}}})"));
        Check(bad["parts"]["scar"].value("remove", false),
            "a non-boolean show in the delta does not throw nor take back remove");
    }

    // ----------------------------------------------------- shape: additive
    std::cout << "[2] shape.descriptors/axes: delta ADDS to base, clamped\n";
    {
        const Json base  = Json::parse(R"({"spec":1,"shape":{"descriptors":{"jaw_strength":0.4}}})");
        const Json delta = Json::parse(R"({"shape":{"descriptors":{"jaw_strength":0.4}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(std::abs(merged["shape"]["descriptors"]["jaw_strength"].get<double>() - 0.8) < 1e-9,
            "0.4 + 0.4 = 0.8");
    }
    {
        const Json base  = Json::parse(R"({"spec":1,"shape":{"descriptors":{"jaw_strength":0.8}}})");
        const Json delta = Json::parse(R"({"shape":{"descriptors":{"jaw_strength":0.5}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["shape"]["descriptors"]["jaw_strength"].get<double>() == 1.0,
            "0.8 + 0.5 clamps to 1.0, not 1.3");
    }
    {
        const Json base  = Json::parse(R"({"spec":1,"shape":{"axes":{"nose_long_short":-0.6}}})");
        const Json delta = Json::parse(R"({"shape":{"axes":{"nose_long_short":-0.6}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["shape"]["axes"]["nose_long_short"].get<double>() == -1.0,
            "-0.6 + -0.6 clamps to -1.0, not -1.2");
    }
    {
        // A descriptor only in delta (absent from base) starts from 0.
        const Json base  = Json::parse(R"({"spec":1})");
        const Json delta = Json::parse(R"({"shape":{"descriptors":{"lip_fullness":0.3}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["shape"]["descriptors"]["lip_fullness"].get<double>() == 0.3,
            "new descriptor starts from 0 + delta");
    }
    {
        // A descriptor only in base (untouched by delta) is preserved as-is.
        const Json base  = Json::parse(R"({"spec":1,"shape":{"descriptors":{"cheekbone_height":0.5}}})");
        const Json delta = Json::parse(R"({"shape":{"descriptors":{"jaw_strength":0.2}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["shape"]["descriptors"]["cheekbone_height"].get<double>() == 0.5,
            "untouched descriptor preserved");
        Check(merged["shape"]["descriptors"]["jaw_strength"].get<double>() == 0.2,
            "new descriptor merged in alongside the preserved one");
    }
    {
        // 2026-08-10: an llm delta fragment can hit the same flat-shape
        // malformation as a full "Describe" response (values placed
        // directly under "shape", skipping "descriptors"). Before this
        // fix the for-loop over {"axes","descriptors"} found neither key
        // and silently no-opped, dropping the whole adjustment.
        const Json base  = Json::parse(R"({"spec":1})");
        const Json delta = Json::parse(R"({"shape":{"lip_fullness":0.5}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["shape"]["descriptors"]["lip_fullness"].get<double>() == 0.5,
            "flat shape delta (missing descriptors wrapper) is not dropped");
    }
    {
        // Same fallback, but accumulating onto an existing descriptor -
        // confirms the flat delta still goes through the normal
        // add-and-clamp policy, not a plain overwrite.
        const Json base  = Json::parse(R"({"spec":1,"shape":{"descriptors":{"jaw_strength":0.4}}})");
        const Json delta = Json::parse(R"({"shape":{"jaw_strength":0.4}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(std::abs(merged["shape"]["descriptors"]["jaw_strength"].get<double>() - 0.8) < 1e-9,
            "flat shape delta still accumulates (0.4 + 0.4 = 0.8), not overwrites");
    }

    // --------------------------------------------------------- parts: union
    std::cout << "[3] parts.*.keywords: union, deduplicated, base-first order\n";
    {
        const Json base  = Json::parse(R"({"spec":1,"parts":{"hair":{"keywords":["wavy"]}}})");
        const Json delta = Json::parse(R"({"parts":{"hair":{"keywords":["long","wavy"]}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        const auto keywords = merged["parts"]["hair"]["keywords"].get<std::vector<std::string>>();
        Check(keywords.size() == 2, "duplicate 'wavy' not repeated (2 unique, not 3)");
        Check(VecContains(keywords, std::string("wavy")), "base keyword kept");
        Check(VecContains(keywords, std::string("long")), "delta keyword added");
        Check(keywords[0] == "wavy", "base order preserved first");
    }
    {
        // A slot only in base (untouched by delta) is preserved.
        const Json base  = Json::parse(R"({"spec":1,"parts":{"eyes":{"keywords":["blue"]}}})");
        const Json delta = Json::parse(R"({"parts":{"hair":{"keywords":["long"]}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["parts"]["eyes"]["keywords"][0] == "blue", "untouched slot preserved");
        Check(merged["parts"]["hair"]["keywords"][0] == "long", "new slot added");
    }
    {
        // D033 (2026-08-10): CONFIRMED IN-GAME CRASH, reproduced exactly.
        // RuleParser emits an unrequested parts.<slot> as the bare string
        // "" (its "no preference" shape) rather than an object or an
        // absent key. A delta that DOES fill that slot made
        // baseSlot.value("keywords", ...) throw nlohmann::json
        // type_error.306 ("cannot use value() with string") - an uncaught
        // C++ exception inside the SKSE task queue, which crashed the
        // whole game process, not just this feature. This is the exact
        // base/delta shape from the crashing session's Likeness.log.
        const Json base = Json::parse(
            R"({"spec":1,"parts":{"brows":"","eyes":"","facial_hair":"",)"
            R"("hair":{"keywords":["long","wavy"]},"scar":""}})");
        const Json delta = Json::parse(R"({"parts":{"eyes":{"keywords":["green"]}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["parts"]["eyes"]["keywords"][0] == "green",
            "D033: string-shaped base slot no longer crashes - delta "
            "keywords land as if there had been no prior preference");
        Check(merged["parts"]["hair"]["keywords"].size() == 2,
            "D033: unrelated slots (real objects) untouched by the fix");
    }
    {
        // D033 safety net, black-box: whatever shape base/delta take,
        // Merge() must never propagate an exception out to its caller (an
        // SKSE task queue callback with no engine-side exception boundary
        // above it - any throw there crashes the whole game, confirmed).
        // A base spec that is itself a bare string is the most degenerate
        // input short of invalid JSON (which cannot reach this function -
        // it only ever receives already-parsed json values).
        const Json base = Json::parse(R"("not an object at all")");
        const Json delta = Json::parse(R"({"parts":{"eyes":{"keywords":["green"]}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged.is_object(), "D033: degenerate non-object base never crashes Merge()");
    }

    // ----------------------------------------------------- colors: override
    std::cout << "[4] colors: delta overrides per-key, base keys preserved\n";
    {
        const Json base  = Json::parse(R"({"spec":1,"colors":{"hair":"blond","skin":"pale"}})");
        const Json delta = Json::parse(R"({"colors":{"hair":"red"}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["colors"]["hair"] == "red", "hair color overridden");
        Check(merged["colors"]["skin"] == "pale", "skin color preserved");
    }

    // ----------------------------------------------------- makeup: replace
    std::cout << "[5] makeup.<category>: delta replaces the WHOLE category\n";
    {
        const Json base = Json::parse(R"({"spec":1,"makeup":{
            "lips":{"color":"red","intensity":0.5},
            "eyeliner":{"color":"black","intensity":0.8}}})");
        const Json delta = Json::parse(R"({"makeup":{"lips":{"color":"rose","intensity":0.3}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["makeup"]["lips"]["color"] == "rose", "lips fully replaced");
        Check(merged["makeup"]["lips"]["intensity"].get<double>() == 0.3,
            "lips intensity replaced too (whole object, not merged field)");
        Check(merged["makeup"]["eyeliner"]["color"] == "black",
            "untouched category preserved");
    }

    // ---------------------------------------------- marks.warpaint: special
    std::cout << "[6] marks.warpaint: color/intensity replace, keywords union\n";
    {
        const Json base = Json::parse(R"({"spec":1,"marks":{"warpaint":{
            "keywords":["nord"],"color":"#2244AA","intensity":0.5}}})");
        const Json delta = Json::parse(R"({"marks":{"warpaint":{
            "keywords":["stripe"],"intensity":0.8}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        const auto keywords =
            merged["marks"]["warpaint"]["keywords"].get<std::vector<std::string>>();
        Check(VecContains(keywords, std::string("nord")) &&
                  VecContains(keywords, std::string("stripe")),
            "warpaint keywords unioned");
        Check(merged["marks"]["warpaint"]["intensity"].get<double>() == 0.8,
            "warpaint intensity replaced");
        Check(merged["marks"]["warpaint"]["color"] == "#2244AA",
            "warpaint color preserved (delta did not touch it)");
    }
    std::cout << "[7] marks.freckles/dirt: whole-category replace like makeup\n";
    {
        const Json base  = Json::parse(R"({"spec":1,"marks":{"freckles":{"intensity":0.3}}})");
        const Json delta = Json::parse(R"({"marks":{"freckles":{"intensity":0.6}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["marks"]["freckles"]["intensity"].get<double>() == 0.6,
            "freckles intensity replaced");
    }

    // -------------------------------------------------------------- generic
    std::cout << "[8] generic policy: unknown key, empty delta, empty base\n";
    {
        const Json base  = Json::parse(R"({"spec":1})");
        const Json delta = Json::parse(R"({"futureKey":{"anything":1}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged.contains("futureKey"), "unknown top-level key adopted, never dropped");
    }
    {
        const Json base  = Json::parse(R"({"spec":1,"identity":{"race":"nord"}})");
        const Json delta = Json::object();
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged == base, "empty delta is a no-op");
    }
    {
        const Json base  = Json::object();
        const Json delta = Json::parse(R"({"spec":1,"identity":{"race":"khajiit"}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["identity"]["race"] == "khajiit", "empty base + full delta = delta wins");
    }
    {
        const Json base   = Json::parse(R"({"spec":1,"identity":{"race":"nord"}})");
        const auto merged = SpecMerge::Merge(base, Json::parse(R"({"spec":7})"));
        Check(merged["spec"].get<int>() == 1, "spec version always kept from base, never from delta");
    }

    // ----------------------------------------- K10b: removal sign and unmatched
    std::cout << "[8b] remove sign and unmatched words (K10b)\n";
    {
        // Keywords still only UNION: the sign is a separate key.
        const Json base  = Json::parse(R"({"spec":1,"parts":{"hair":{"keywords":["wavy"]}}})");
        const Json delta = Json::parse(R"({"parts":{"hair":{"keywords":["long"]}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["parts"]["hair"]["keywords"].get<std::vector<std::string>>().size() == 2,
            "keywords still union (wavy + long)");
    }
    {
        const Json base  = Json::parse(R"({"spec":1,"identity":{"sex":"male"}})");
        const Json delta = Json::parse(R"({"parts":{"facial_hair":{"remove":true}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(merged["parts"]["facial_hair"].value("remove", false), "a delta's remove lands in the spec");
        Check(AttrSpec::Spec::Parse(merged).parts.at("facial_hair").remove, "and AttrSpec reads it back");
    }
    {
        // "no beard", then "a long beard": the later request wins.
        const Json base  = Json::parse(R"({"spec":1,"parts":{"facial_hair":{"remove":true}}})");
        const Json delta = Json::parse(R"({"parts":{"facial_hair":{"keywords":["long"]}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        Check(!merged["parts"]["facial_hair"].value("remove", false), "keywords after a removal clear the sign");
        Check(merged["parts"]["facial_hair"]["keywords"][0] == "long", "and the keywords are kept");
    }
    {
        // "a long beard", then "no beard": the removal wins and the old keywords stop mattering.
        const Json base  = Json::parse(R"({"spec":1,"parts":{"facial_hair":{"keywords":["long"]}}})");
        const Json delta = Json::parse(R"({"parts":{"facial_hair":{"remove":true}}})");
        const auto merged = SpecMerge::Merge(base, delta);
        const auto parsed = AttrSpec::Spec::Parse(merged);
        Check(parsed.parts.at("facial_hair").remove, "a later removal sets the sign");
        Check(parsed.parts.at("facial_hair").keywords.empty() ||
                  parsed.parts.at("facial_hair").remove,
            "the sign is what the resolver reads first");
    }
    {
        const Json base  = Json::parse(R"({"spec":1,"unmatched":["wavy"]})");
        const Json delta = Json::parse(R"({"unmatched":["wavy","green"]})");
        const auto merged = SpecMerge::Merge(base, delta);
        const auto words = merged["unmatched"].get<std::vector<std::string>>();
        Check(words.size() == 2 && words[0] == "wavy" && words[1] == "green", "unmatched words union, no repeat");
    }

    // -------------------------------------------------- realistic pipeline
    std::cout << "[9] realistic multi-step iteration + AttrSpec re-parse\n";
    {
        Json current = Json::parse(R"({"spec":1,"identity":{"race":"nord","sex":"female"},
            "parts":{"hair":{"keywords":["wavy"]}},
            "shape":{"descriptors":{"jaw_strength":0.2}}})");
        current = SpecMerge::Merge(current, Json::parse(
            R"({"shape":{"descriptors":{"jaw_strength":0.3}},
                "parts":{"hair":{"keywords":["long"]}}})"));
        current = SpecMerge::Merge(current, Json::parse(
            R"({"colors":{"hair":"red"}})"));
        Check(std::abs(current["shape"]["descriptors"]["jaw_strength"].get<double>() - 0.5) < 1e-9,
            "two deltas accumulate: 0.2 + 0.3 = 0.5");
        const auto keywords = current["parts"]["hair"]["keywords"].get<std::vector<std::string>>();
        Check(keywords.size() == 2, "hair keywords accumulated across two merges");
        Check(current["colors"]["hair"] == "red", "third delta's color applied");
        const auto normalized = AttrSpec::Spec::Parse(current);
        Check(normalized.parseWarnings.empty(),
            "merged spec still parses with zero warnings (AttrSpec compatible)");
    }

    // ---------------------------------------------------------- PresetNaming
    std::cout << "[10] PresetNaming::Sanitize\n";
    Check(PresetNaming::Sanitize("Warrior Nord") == "Warrior Nord", "plain name passes through");
    Check(PresetNaming::Sanitize("  spaced   out  ") == "spaced out",
        "whitespace trimmed and collapsed");
    Check(PresetNaming::Sanitize("../../etc/passwd").find('/') == std::string::npos,
        "path separators stripped");
    Check(PresetNaming::Sanitize("../../etc/passwd").find("..") == std::string::npos,
        "no path traversal sequence survives (dots are stripped entirely)");
    Check(PresetNaming::Sanitize("Nord: the \"Brave\" One!") == "Nord the Brave One",
        "punctuation stripped, letters/spaces kept");
    Check(PresetNaming::Sanitize("") == "Likeness_Saved", "empty name falls back");
    Check(PresetNaming::Sanitize("   ") == "Likeness_Saved", "whitespace-only name falls back");
    Check(PresetNaming::Sanitize("!!!@@@###") == "Likeness_Saved",
        "name with nothing sanitizable falls back");
    Check(PresetNaming::Sanitize(std::string(200, 'a')).size() == 64,
        "long name truncated to default max length");
    {
        // UTF-8 bytes for "cafe with acute e, facade with cedilla c" written
        // as \x escapes (not literal characters) to keep this source file
        // pure ASCII per the project rules, while still exercising non-ASCII
        // byte stripping at runtime.
        const std::string accented = "caf\xC3\xA9" " fa\xC3\xA7" "ade";
        const auto sanitized = PresetNaming::Sanitize(accented);
        Check(sanitized.find('\xC3') == std::string::npos,
            "non-ASCII bytes dropped, not mangled into replacement characters");
        Check(sanitized == "caf faade", "accented letters vanish with their byte, ASCII around them kept");
    }
    Check(PresetNaming::Sanitize("My-Preset_02") == "My-Preset_02",
        "dash and underscore preserved");

    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES") << " ("
              << (g_checks - g_failures) << "/" << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}
