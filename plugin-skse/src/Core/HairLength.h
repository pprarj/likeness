#pragma once

// Hair length without the YPS banks (K10j, D113 and D115).
//
// A hair's length comes from one of three sources, in this order:
//   1. the YPS Immersive Fashion bank, when the player has it and it labels
//      the hair (Core/HairBank, D023) - it wins;
//   2. the measured table shipped as a pack (data/packs/hair-length.json):
//      the lowest vertex of the hair and its extra parts in reference
//      skeleton units, classified by fixed cuts at skeleton landmarks;
//   3. the hair's own name ("Long", "Short", "Bald" as whole tokens), the
//      last resort, always reported as such.
// A hair none of them knows stays neutral: it is never excluded, never
// favored.
//
// Pure logic, no engine includes - compiles in the offline test harness.

#include "CatalogModel.h"
#include "HairBank.h"
#include "Packs.h"

#include <optional>
#include <set>
#include <string>

namespace Likeness::HairLength
{
    // The measured classes, shortest first.
    enum class Class
    {
        kShaved,
        kShort,
        kChin,
        kShoulder,
        kLong,
        kVeryLong
    };

    [[nodiscard]] const char* ClassName(Class a_class);
    [[nodiscard]] std::string ClassList(const std::set<Class>& a_classes);

    // The cuts (D113), reference skeleton units (XP32 female, HPH head).
    // zmin >= chin: short, or shaved when the shell is thinner than
    // kShavedThickness; then chin length down to the clavicle bone, shoulder
    // length down to midway clavicle - spine2, long down to the spine1 bone,
    // very long below.
    inline constexpr double kChinZ           = 114.051;
    inline constexpr double kClavicleZ       = 109.742;
    inline constexpr double kShoulderZ       = 100.4955;
    inline constexpr double kSpine1Z         = 81.443;
    inline constexpr double kShavedThickness = 1.5;

    [[nodiscard]] Class Classify(double a_zmin, std::optional<double> a_thickness);

    // Which classes a YPS stage range means (D113 agreement table: 1-3
    // shaved, 4-5 short, 6-7 chin, 8-9 shoulder, 10-11 long, 12-21 very
    // long). Used to turn the parser's length phrases into classes.
    [[nodiscard]] Class ClassOfStage(int a_stage);
    [[nodiscard]] std::set<Class> ClassesForStages(int a_minStage, int a_maxStage);

    // Source (c): whole name tokens of editorID + name. "long" -> long or
    // very long, "short" -> short or chin, "bald"/"shaved"/"buzzed"/"buzzcut"
    // -> shaved. Contradictory tokens or none: empty.
    [[nodiscard]] std::set<Class> ClassesOfName(const std::string& a_editorID,
        const std::string& a_name);

    enum class Source
    {
        kNone,
        kYps,
        kTable,
        kName
    };
    [[nodiscard]] const char* SourceName(Source a_source);

    struct Measure
    {
        Source                         source{ Source::kNone };
        std::set<Class>                classes;  // what the source says it is
        std::optional<HairBank::Label> label;    // kYps
        std::optional<double>          zmin;     // kTable

        // "long (table, zmin 95.2)", "chin length (YPS stages 6)", "unknown".
        [[nodiscard]] std::string Describe() const;
    };

    // Precedence YPS > table > name. a_bank / a_packs may be nullptr.
    [[nodiscard]] Measure MeasureOf(const HairBank::Bank* a_bank,
        const Packs::PackSet* a_packs, const CatalogModel::HeadPartEntry& a_part);

    enum class Fit
    {
        kIn,
        kOut,
        kUnknown
    };

    // The YPS label is judged by its stages and categories, exactly as the
    // bank filter always did. Table and name are judged by class against
    // a_wanted; they cannot judge a style, so a style-only request leaves
    // them unknown.
    [[nodiscard]] Fit FitOf(const Measure& a_measure, const HairBank::Request& a_request,
        const std::set<Class>& a_wanted);

    // The length and style phrases the installed hairs can serve, for the
    // parsers (never advertise what cannot resolve). Style phrases only come
    // from the bank.
    [[nodiscard]] std::set<std::string> ServablePhrases(const HairBank::Bank* a_bank,
        const Packs::PackSet* a_packs, const CatalogModel::Catalog& a_catalog);
}
