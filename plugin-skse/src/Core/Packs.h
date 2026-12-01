#pragma once

// Descriptor knowledge as DATA (the backlog B6, layer 2): the vanilla axis
// table, the extended-slider table and the per-ecosystem corrections used to
// live in Resolver.cpp as constexpr tables; they now live in JSON "packs" the
// player's install carries in Data/SKSE/Plugins/Likeness/packs/. The DLL grows
// with logic, not with vocabulary.
//
// Pack file format (version 1, ASCII):
//   {
//     "version": 1,
//     "name": "hph-female",
//     "priority": 10,                // load order: low first, later wins
//     "vocabulary": false,           // true = its descriptors are advertised to
//                                    // the random generator (KnownDescriptorNames)
//     "activation": {                // every present condition must hold
//       "sex": "female",             // "any" (default) | "female" | "male"
//       "plugins_any": ["high poly head"],   // substring of a plugin name in the catalog
//       "sliders_any": ["LDD_CVEO_GeneralLashLength"]  // slider installed for race+sex
//     },
//     "vanilla":  [ { "descriptor": "jaw_width", "axis": 3, "weight": 1.0 } ],
//     "extended": [ { "descriptor": "mouth_width", "slider": "CME_MouthWidth",
//                     "scale": 0.8, "limit": 1.0 } ],
//     "limits":   [ { "slider": "EFM_Cheek_Height", "limit": 3.3 } ],
//     "known":    [ "AC_", "*Goam_" ],  // sliders the engine knows but never moves
//     "hair_length": [                  // measured hair length (Core/HairLength.h)
//       { "plugin": "Skyrim.esm", "editor_id": "HairFemaleNord21",
//         "zmin": 116.309, "thickness": 8.0 } ]   // thickness optional
//   }
//
// hair_length rows are keyed by plugin + editor ID (case-insensitive) and are
// not subject to "activation": each row names its own hair. A pack that
// carries only hair_length rows is never listed by Activate.
//
// Pure logic, no engine includes - compiles in the offline test harness. The
// one filesystem touch (LoadFromPath) uses std::filesystem only.

#include "CatalogModel.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::Packs
{
    using Json = nlohmann::json;

    // One vanilla contribution: descriptor -> morph axis (index into
    // TESNPC::FaceData::Morphs, 0..17) with a weight.
    struct VanillaRow
    {
        std::string descriptor;
        int         axis{ 0 };
        double      weight{ 0.0 };
    };

    // One extended-slider contribution: descriptor -> RaceMenu slider.
    // Emitted only when the slider is installed for the resolved race+sex.
    struct ExtendedRow
    {
        std::string descriptor;
        std::string slider;
        double      scale{ 0.0 };
        double      limit{ 0.0 };  // |accumulated value| saturates toward this
    };

    struct LimitRow
    {
        std::string slider;
        double      limit{ 0.0 };
    };

    // One measured hair (K10j): the lowest vertex of the hair and its extra
    // parts in reference skeleton units, and above the chin the shell
    // thickness (p95 distance to the head). Core/HairLength classifies it.
    struct HairLengthRow
    {
        std::string           plugin;
        std::string           editorID;
        double                zmin{ 0.0 };
        std::optional<double> thickness;
    };

    struct Activation
    {
        std::string              sex{ "any" };  // "any" | "female" | "male"
        std::vector<std::string> pluginsAny;    // lowercase substrings
        std::vector<std::string> slidersAny;
    };

    struct Pack
    {
        std::string name;
        int         priority{ 0 };
        bool        vocabulary{ false };
        Activation  activation;

        std::vector<VanillaRow>  vanilla;
        std::vector<ExtendedRow> extended;
        std::vector<LimitRow>    limits;
        std::vector<std::string> known;

        // "plugin|editorid", lowercased -> row.
        std::map<std::string, HairLengthRow> hairLength;
    };

    // The lookup key of a hair_length row: "plugin|editorid", lowercased.
    [[nodiscard]] std::string HairLengthKey(const std::string& a_plugin,
        const std::string& a_editorID);

    struct PackSet
    {
        std::vector<Pack> packs;  // sorted by (priority, name)

        // Load trail: missing path, skipped files and why, per-file counts.
        // The pure module cannot log; the runtime caller forwards these.
        std::vector<std::string> loadLog;

        [[nodiscard]] bool Loaded() const { return !packs.empty(); }

        // The measured row for one hair; the pack loaded last wins. nullptr
        // when no pack measured it.
        [[nodiscard]] const HairLengthRow* FindHairLength(const std::string& a_plugin,
            const std::string& a_editorID) const;
        [[nodiscard]] std::size_t HairLengthCount() const;
    };

    // Parses one pack document into a_set. A malformed document is skipped and
    // recorded in loadLog (with a_source), never fatal. Returns true if added.
    bool AddPackJson(PackSet& a_set, const std::string& a_source, const Json& a_document);

    // a_path is one pack file or a directory of "*.json" files. Missing path,
    // unreadable or invalid files: recorded in loadLog with the path, the rest
    // still loads.
    [[nodiscard]] PackSet LoadFromPath(const std::string& a_path);

    // Runtime set: loaded once per process from Data/SKSE/Plugins/Likeness/packs
    // (packs cannot change while the game runs). Offline tests call
    // SetRuntimeOverride instead, before the first Resolve.
    [[nodiscard]] const PackSet& RuntimePacks();
    void SetRuntimeOverride(PackSet a_set);

    // Origin label: rows of the pack named "core" (the old compiled tables) are
    // "table"; any other pack is "pack:<name>"; a token match is "token".
    inline constexpr const char* kOriginToken = "token";
    inline constexpr const char* kOriginTable = "table";

    struct ActiveExtended
    {
        std::string descriptor;
        std::string slider;
        double      scale{ 0.0 };
        double      limit{ 0.0 };
        std::string origin;
    };

    struct ActiveLimit
    {
        double      limit{ 0.0 };
        std::string origin;
    };

    // The packs that apply to one resolved race+sex, merged in load order:
    // a later pack replaces an earlier row with the same key (descriptor+axis
    // for vanilla, descriptor+slider for extended) in place.
    struct Active
    {
        std::vector<VanillaRow>               vanilla;
        std::vector<ActiveExtended>           extended;
        std::map<std::string, ActiveLimit>    limits;  // slider -> override
        std::vector<std::string>              known;
        std::vector<std::string>              packNames;  // activated, in order
        // Activated packs other than "core" that carry vanilla, extended or
        // limit rows (a pack with only "known" entries changes no value).
        std::vector<std::string>              contributing;

        [[nodiscard]] bool HasDescriptor(const std::string& a_name) const;
        [[nodiscard]] bool HasVanilla(const std::string& a_name) const;
        [[nodiscard]] bool HasExtended(const std::string& a_name) const;
        // Some pack row or limit row names this slider.
        [[nodiscard]] bool CoversSlider(const std::string& a_slider) const;
        // The slider is in a "known" list: the engine knows it and never moves it.
        [[nodiscard]] bool IsKnown(const std::string& a_slider) const;
    };

    [[nodiscard]] Active Activate(const PackSet& a_set, const CatalogModel::Catalog& a_catalog,
        const CatalogModel::RaceSexData& a_sexData, bool a_female);

    // ---- Layer 1 (backlog B6): conservative name matching -------------------
    //
    // A slider that no active pack covers and no "known" entry silences is
    // matched against the descriptor names by TOKENS: the slider name loses
    // its pack prefix (everything before the first '_', or a two-letter
    // sorting prefix such as the UBE "DI"/"DH"), is split at CamelCase, '_'
    // and digit boundaries, plural-folded ("eyes" -> "eye") and compared as a
    // SET with the descriptor name ("mouth_width" -> {mouth, width}). Equal
    // sets match; anything else does not move (it degrades safely, D-note).
    // The value is deliberately below every curated row: the signs are
    // assumptions (V030) and the match is a guess about the name, not data.
    inline constexpr double kTokenScale = 0.3;
    inline constexpr double kTokenLimit = 0.5;

    // Sorted, space-joined token set of a descriptor name; empty when it has
    // fewer than two tokens (a one-word key would match too much).
    [[nodiscard]] std::string DescriptorTokenKey(const std::string& a_descriptor);
    // Same for a slider name (after the prefix is dropped).
    [[nodiscard]] std::string SliderTokenKey(const std::string& a_slider);

    // Descriptor names (vanilla + extended, first-seen order) of the packs
    // flagged "vocabulary": what the random generator may sample.
    [[nodiscard]] std::vector<std::string> VocabularyDescriptors(const PackSet& a_set);
}
