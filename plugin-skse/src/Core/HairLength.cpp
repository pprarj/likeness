#include "HairLength.h"

#include "ParserVocab.h"

#include <algorithm>
#include <format>

namespace Likeness::HairLength
{
    namespace
    {
        std::string PluginOf(const std::string& a_formIdentifier)
        {
            const auto bar = a_formIdentifier.find('|');
            return bar == std::string::npos ? a_formIdentifier : a_formIdentifier.substr(0, bar);
        }

        bool Intersects(const std::set<Class>& a_lhs, const std::set<Class>& a_rhs)
        {
            return std::any_of(a_lhs.begin(), a_lhs.end(),
                [&](Class a_class) { return a_rhs.contains(a_class); });
        }

        bool StagesInRange(const HairBank::Label& a_label, int a_min, int a_max)
        {
            return std::any_of(a_label.stages.begin(), a_label.stages.end(),
                [&](int a_stage) { return a_stage >= a_min && a_stage <= a_max; });
        }
    }

    const char* ClassName(Class a_class)
    {
        switch (a_class) {
        case Class::kShaved: return "shaved";
        case Class::kShort: return "short";
        case Class::kChin: return "chin length";
        case Class::kShoulder: return "shoulder length";
        case Class::kLong: return "long";
        case Class::kVeryLong: return "very long";
        }
        return "unknown";
    }

    std::string ClassList(const std::set<Class>& a_classes)
    {
        std::string out;
        std::size_t index = 0;
        for (const auto cls : a_classes) {
            if (index > 0) {
                out += index + 1 == a_classes.size() ? " or " : ", ";
            }
            out += ClassName(cls);
            ++index;
        }
        return out;
    }

    Class Classify(double a_zmin, std::optional<double> a_thickness)
    {
        if (a_zmin >= kChinZ) {
            return a_thickness && *a_thickness < kShavedThickness ? Class::kShaved : Class::kShort;
        }
        if (a_zmin >= kClavicleZ) {
            return Class::kChin;
        }
        if (a_zmin >= kShoulderZ) {
            return Class::kShoulder;
        }
        if (a_zmin >= kSpine1Z) {
            return Class::kLong;
        }
        return Class::kVeryLong;
    }

    Class ClassOfStage(int a_stage)
    {
        if (a_stage <= 3) {
            return Class::kShaved;
        }
        if (a_stage <= 5) {
            return Class::kShort;
        }
        if (a_stage <= 7) {
            return Class::kChin;
        }
        if (a_stage <= 9) {
            return Class::kShoulder;
        }
        if (a_stage <= 11) {
            return Class::kLong;
        }
        return Class::kVeryLong;
    }

    std::set<Class> ClassesForStages(int a_minStage, int a_maxStage)
    {
        std::set<Class> out;
        for (int stage = a_minStage; stage <= a_maxStage && stage > 0; ++stage) {
            out.insert(ClassOfStage(stage));
        }
        return out;
    }

    std::set<Class> ClassesOfName(const std::string& a_editorID, const std::string& a_name)
    {
        const auto tokens = ParserVocab::Tokenize(a_editorID + " " + a_name);
        const auto has = [&](const char* a_word) {
            return std::find(tokens.begin(), tokens.end(), a_word) != tokens.end();
        };
        const bool isLong   = has("long");
        const bool isShort  = has("short");
        const bool isShaved = has("bald") || has("shaved") || has("buzzed") || has("buzzcut");
        if (static_cast<int>(isLong) + static_cast<int>(isShort) + static_cast<int>(isShaved) != 1) {
            return {};
        }
        if (isLong) {
            return { Class::kLong, Class::kVeryLong };
        }
        if (isShort) {
            return { Class::kShort, Class::kChin };
        }
        return { Class::kShaved };
    }

    const char* SourceName(Source a_source)
    {
        switch (a_source) {
        case Source::kYps: return "YPS";
        case Source::kTable: return "table";
        case Source::kName: return "name";
        case Source::kNone: break;
        }
        return "none";
    }

    std::string Measure::Describe() const
    {
        switch (source) {
        case Source::kYps: {
            std::string stages;
            if (label) {
                for (const auto stage : label->stages) {
                    stages += (stages.empty() ? "" : ",") + std::to_string(stage);
                }
            }
            return std::format("{} (YPS stages {})", ClassList(classes), stages);
        }
        case Source::kTable:
            return std::format("{} (table, zmin {:.1f})", ClassList(classes), zmin.value_or(0.0));
        case Source::kName:
            return std::format("{} (by name)", ClassList(classes));
        case Source::kNone: break;
        }
        return "no length data";
    }

    Measure MeasureOf(const HairBank::Bank* a_bank, const Packs::PackSet* a_packs,
        const CatalogModel::HeadPartEntry& a_part)
    {
        Measure out;
        if (a_bank && a_bank->Loaded()) {
            if (auto label = HairBank::Lookup(*a_bank, a_part.formIdentifier, a_part.editorID)) {
                out.source = Source::kYps;
                for (const auto stage : label->stages) {
                    out.classes.insert(ClassOfStage(stage));
                }
                out.label = std::move(label);
                return out;
            }
        }
        if (a_packs) {
            if (const auto* row = a_packs->FindHairLength(PluginOf(a_part.formIdentifier),
                    a_part.editorID)) {
                out.source = Source::kTable;
                out.classes.insert(Classify(row->zmin, row->thickness));
                out.zmin = row->zmin;
                return out;
            }
        }
        out.classes = ClassesOfName(a_part.editorID, a_part.name);
        if (!out.classes.empty()) {
            out.source = Source::kName;
        }
        return out;
    }

    Fit FitOf(const Measure& a_measure, const HairBank::Request& a_request,
        const std::set<Class>& a_wanted)
    {
        if (a_measure.source == Source::kNone) {
            return Fit::kUnknown;
        }
        if (a_measure.source == Source::kYps) {
            if (a_request.HasLength() &&
                !StagesInRange(*a_measure.label, a_request.minStage, a_request.maxStage)) {
                return Fit::kOut;
            }
            if (!a_request.categories.empty()) {
                const bool matches = std::any_of(a_measure.label->categories.begin(),
                    a_measure.label->categories.end(),
                    [&](const std::string& a_code) { return a_request.categories.contains(a_code); });
                if (!matches) {
                    return Fit::kOut;
                }
            }
            return Fit::kIn;
        }
        if (!a_request.HasLength()) {
            return Fit::kUnknown;  // table and name cannot judge a style
        }
        return Intersects(a_measure.classes, a_wanted) ? Fit::kIn : Fit::kOut;
    }

    std::set<std::string> ServablePhrases(const HairBank::Bank* a_bank,
        const Packs::PackSet* a_packs, const CatalogModel::Catalog& a_catalog)
    {
        std::set<std::string> phrases;
        if (a_bank && a_bank->Loaded()) {
            phrases = HairBank::ServablePhrases(*a_bank, a_catalog);
        }

        std::vector<Measure> measures;
        for (const auto& part : a_catalog.headParts) {
            if (part.type != CatalogModel::PartType::kHair || part.extraPart || !part.playable) {
                continue;
            }
            auto measure = MeasureOf(a_bank, a_packs, part);
            if (measure.source == Source::kTable || measure.source == Source::kName) {
                measures.push_back(std::move(measure));
            }
        }
        for (const auto& phrase : HairBank::LengthPhrases()) {
            if (phrases.contains(phrase.phrase)) {
                continue;
            }
            const auto wanted = ClassesForStages(phrase.minStage, phrase.maxStage);
            const bool served = std::any_of(measures.begin(), measures.end(),
                [&](const Measure& a_measure) { return Intersects(a_measure.classes, wanted); });
            if (served) {
                phrases.insert(phrase.phrase);
            }
        }
        return phrases;
    }
}
