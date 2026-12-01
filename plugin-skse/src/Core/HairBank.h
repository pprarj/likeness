#pragma once

// Optional integration with the YPS Immersive Fashion hair length banks
// (the backlog B2, runtime-read variant).
//
// YPS ships curated per-plugin JSON banks in Data/SKSE/Plugins/ypsFashion/
// ("<plugin>.esp.json"), each mapping "<stage><category>" keys to lists of
// editorID PREFIXES (case-insensitive). Stage is the 1..21 hair length class
// and category is the style type. Both legends were read from the installed
// mod's own files (never assumed):
//   - stages:     yps Docs "For Modders.txt" line 229 and
//                 ypsFashion/ypsHairgrowthDatabase.json lines 95-114
//                 ([1]=bald ... [8]=shoulder length ... [21]=rapunzel length)
//   - categories: ypsFashion/ypsHairgrowthDatabase.json lines 116-123:
//                 st=standard(straight), pe=perm(curly), br=braid,
//                 po=ponytail/pinned-up, bu=buzzed nape, bm=broad mohawk,
//                 nm=narrow mohawk
//
// This module only READS banks the player already has installed - nothing is
// redistributed (the embed variant is gated on the YPS author's permission,
// the backlog B2). No bank present = empty Bank = every consumer keeps
// its exact pre-existing behavior. The bank only ever LABELS hairs that
// exist in the installed catalog - it can never introduce a reference.
//
// Pure logic, no engine includes - compiles in the offline test harness.
// The one filesystem touch (LoadFromDirectory) uses std::filesystem only.

#include "CatalogModel.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::HairBank
{
    using Json = nlohmann::json;

    // One labeled prefix from one plugin's bank file.
    struct Entry
    {
        std::string prefixLower;  // editorID prefix, lowercased
        int         stage{ 0 };   // 1..21
        std::string category;     // "st", "pe", "br", "po", "bu", "bm", "nm"
    };

    struct Bank
    {
        // Lowercased plugin filename ("ks hairdo's.esp") -> its entries.
        std::map<std::string, std::vector<Entry>> plugins;
        int fileCount{ 0 };

        // Human-readable load trail (missing dir, skipped files, per-file
        // entry counts). Pure module cannot log; runtime callers forward
        // these lines to spdlog.
        std::vector<std::string> loadLog;

        [[nodiscard]] bool Loaded() const { return !plugins.empty(); }
        [[nodiscard]] std::size_t EntryCount() const;
    };

    // Parses one bank document ({"stringList": {"8st": ["0Alice", ...]}})
    // into a_bank under a_pluginFileName. Keys that are not
    // "<digits><known category>" are ignored (the yps folder also holds
    // color/config lists in the same stringList shape). Pure - unit-testable
    // without any file.
    void AddBankJson(Bank& a_bank, const std::string& a_pluginFileName,
        const Json& a_document);

    // Loads every "*.esp.json" / "*.esm.json" / "*.esl.json" in a_directory.
    // Missing directory or zero bank files = empty Bank (feature stays off).
    // Malformed files are skipped and recorded in loadLog, never fatal.
    [[nodiscard]] Bank LoadFromDirectory(const std::string& a_directory);

    // Runtime convenience: loads Data/SKSE/Plugins/ypsFashion once per
    // process (banks cannot change while the game runs - same rule as the
    // Likeness.jsonc config, T008b lesson). Offline tests never call this;
    // they use LoadFromDirectory / AddBankJson directly.
    [[nodiscard]] const Bank& RuntimeBank();

    // What the bank says about one installed hair. A style may be listed in
    // several stages/categories (YPS lists a hair everywhere it fits).
    struct Label
    {
        std::set<int>         stages;
        std::set<std::string> categories;
    };

    // Longest-prefix, case-insensitive lookup: the plugin name is taken from
    // a_formIdentifier ("KS Hairdo's.esp|XXXXXX"), then every prefix of
    // maximal matching length contributes its stage/category. Longest-match
    // keeps "0TitaniumPB" (13st) from inheriting "0Titanium" (11br).
    // ASSUMPTION (verification item V022): bank values are treated as prefixes,
    // not exact editorIDs - prefix is the safe superset of both readings.
    [[nodiscard]] std::optional<Label> Lookup(const Bank& a_bank,
        const std::string& a_formIdentifier, const std::string& a_editorID);

    // A length/style request recognized inside parts.hair keywords.
    struct Request
    {
        int                      minStage{ 0 };  // 0 = no length constraint
        int                      maxStage{ 0 };
        std::set<std::string>    categories;     // empty = no style constraint
        std::vector<std::string> phrases;        // what was recognized, for notes

        [[nodiscard]] bool HasLength() const { return minStage > 0; }
        [[nodiscard]] bool Active() const
        {
            return HasLength() || !categories.empty();
        }
    };

    // Scans the keyword list (in order, tokenized on non-alphanumerics, so
    // both ["shoulder length"] and ["shoulder", "length"] are recognized)
    // for length phrases and style-category phrases. Recognized words are
    // REMOVED from a_keywords - they are constraints for the bank filter,
    // not name-substring material. Longest phrase wins; a second length
    // phrase intersects with the first (empty intersection keeps the first
    // and notes the conflict in a_notes).
    // a_withStyles = false (K10j: no bank loaded, so nothing can judge a
    // style) leaves the style phrases in the keywords as name material and
    // recognizes only the length phrases.
    [[nodiscard]] Request ExtractRequest(std::vector<std::string>& a_keywords,
        std::vector<std::string>& a_notes, bool a_withStyles = true);

    // The length phrase table (K10j: Core/HairLength maps each range to its
    // measured classes and advertises what the installed hairs can serve).
    struct LengthPhraseInfo
    {
        std::string phrase;
        int         minStage{ 0 };
        int         maxStage{ 0 };
    };
    [[nodiscard]] std::vector<LengthPhraseInfo> LengthPhrases();

    // The phrases the installed bank can actually serve for the installed
    // catalog: a length phrase is included only when its stage range
    // intersects some installed hair's label; a style phrase only when its
    // category labels some installed hair. This is what gets advertised to
    // the parsers (never advertise what cannot resolve - lesson L1).
    [[nodiscard]] std::set<std::string> ServablePhrases(const Bank& a_bank,
        const CatalogModel::Catalog& a_catalog);
}
