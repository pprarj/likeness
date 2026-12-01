#include "Resolver.h"

#include "Packs.h"
#include "ParserVocab.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <format>
#include <map>
#include <set>

namespace Likeness::Resolver
{
    using CatalogModel::Catalog;
    using CatalogModel::ColorEntry;
    using CatalogModel::HeadPartEntry;
    using CatalogModel::PartType;
    using CatalogModel::RaceEntry;
    using CatalogModel::RaceSexData;
    using CatalogModel::TintEntry;

    namespace
    {
        // ------------------------------------------------------------------
        // Axis names, 1:1 with TESNPC::FaceData::Morphs (TESNPC.h:137-163,
        // confirmed by commonlib-scout). Index 18 (kUnk) is not addressable
        // from the spec.
        // ------------------------------------------------------------------
        constexpr std::array<const char*, 18> kAxisNames = {
            "nose_long_short",          // 0
            "nose_up_down",             // 1
            "jaw_up_down",              // 2
            "jaw_narrow_wide",          // 3
            "jaw_forward_back",         // 4
            "cheeks_up_down",           // 5
            "cheeks_forward_back",      // 6
            "eyes_up_down",             // 7
            "eyes_in_out",              // 8
            "brows_up_down",            // 9
            "brows_in_out",             // 10
            "brows_forward_back",       // 11
            "lips_up_down",             // 12
            "lips_in_out",              // 13
            "chin_narrow_wide",         // 14
            "chin_up_down",             // 15
            "chin_underbite_overbite",  // 16
            "eyes_forward_back",        // 17
        };

        int AxisIndex(const std::string& a_name)
        {
            for (std::size_t i = 0; i < kAxisNames.size(); ++i) {
                if (a_name == kAxisNames[i]) {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        // The descriptor tables (vanilla axes and RaceMenu extended sliders) are
        // data now: Core/Packs.h and data/packs/*.json (K5, backlog B6 layer 2).

        // ------------------------------------------------------------------
        // Named colors (design content, tunable after the visual test round;
        // not an engine fact). Used for makeup/marks colors and as targets
        // for hair-color keyword fallback.
        // ------------------------------------------------------------------
        struct NamedColor
        {
            const char*   name;
            std::uint32_t rgb;
        };
        constexpr std::array<NamedColor, 18> kNamedColors = { {
            { "black", 0x101010 },
            { "white", 0xE8E8E8 },
            { "gray", 0x808080 },
            { "grey", 0x808080 },
            { "red", 0xB02020 },
            { "dark red", 0x701515 },
            { "green", 0x2E8B57 },
            { "blue", 0x2244AA },
            { "brown", 0x5C4033 },
            { "dark brown", 0x362519 },
            { "light brown", 0x8B6B4C },
            { "blond", 0xC9B380 },
            { "blonde", 0xC9B380 },
            { "ginger", 0xB06030 },
            { "auburn", 0x6E2F1A },
            { "rose", 0xC06070 },
            { "purple", 0x70309F },
            { "gold", 0xC5A542 },
        } };

        std::string Lower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char a_ch) { return static_cast<char>(std::tolower(a_ch)); });
            return a_text;
        }

        std::optional<std::uint32_t> ParseColorWord(const std::string& a_color)
        {
            const auto lower = Lower(a_color);
            if (lower.size() == 7 && lower.front() == '#') {
                try {
                    return static_cast<std::uint32_t>(std::stoul(lower.substr(1), nullptr, 16));
                } catch (const std::exception&) {
                    return std::nullopt;
                }
            }
            for (const auto& named : kNamedColors) {
                if (lower == named.name) {
                    return named.rgb;
                }
            }
            return std::nullopt;
        }

        double RgbDistance(std::uint32_t a_lhs, std::uint32_t a_rhs)
        {
            const auto channel = [](std::uint32_t a_color, int a_shift) {
                return static_cast<double>((a_color >> a_shift) & 0xFF);
            };
            const double dr = channel(a_lhs, 16) - channel(a_rhs, 16);
            const double dg = channel(a_lhs, 8) - channel(a_rhs, 8);
            const double db = channel(a_lhs, 0) - channel(a_rhs, 0);
            return std::sqrt(dr * dr + dg * dg + db * db);
        }

        std::uint32_t WithAlpha(std::uint32_t a_rgb, double a_intensity)
        {
            const auto alpha = static_cast<std::uint32_t>(
                std::lround(std::clamp(a_intensity, 0.0, 1.0) * 255.0));
            return (alpha << 24) | (a_rgb & 0xFFFFFF);
        }

        std::uint32_t ScaleLightness(std::uint32_t a_rgb, double a_factor)
        {
            const auto scale = [&](int a_shift) {
                const auto value = static_cast<double>((a_rgb >> a_shift) & 0xFF);
                const auto scaled = std::clamp(value * (1.0 + a_factor), 0.0, 255.0);
                return static_cast<std::uint32_t>(std::lround(scaled)) << a_shift;
            };
            return scale(16) | scale(8) | scale(0);
        }

        // ------------------------------------------------------------------
        // Race and part selection
        // ------------------------------------------------------------------

        const RaceEntry* PickRace(const std::string* a_requested, const Catalog& a_catalog,
            ResolvedFace& a_out)
        {
            std::vector<const RaceEntry*> playable;
            for (const auto& race : a_catalog.races) {
                if (race.playable) {
                    playable.push_back(&race);
                }
            }
            if (playable.empty()) {
                return nullptr;
            }
            std::sort(playable.begin(), playable.end(),
                [](const RaceEntry* a_lhs, const RaceEntry* a_rhs) {
                    return a_lhs->formIdentifier < a_rhs->formIdentifier;
                });

            if (a_requested) {
                const auto wanted = Lower(*a_requested);
                // The colloquial English name a player/LLM types ("dark
                // elf") often is not the vanilla RACE record's own name
                // ("Dunmer") nor a substring of its editorID
                // ("DarkElfRace" has no space) - confirmed 2026-08-10
                // (D032) against the real installed
                // catalog: "dark elf" matched nothing and silently fell
                // back to NordRace. Same aliasing idea as
                // kHairColorAliases below, applied to race names.
                static const std::vector<
                    std::pair<std::string, std::vector<std::string>>>
                    kRaceAliases{
                        { "dark elf", { "dunmer", "darkelf" } },
                        { "wood elf", { "bosmer", "woodelf" } },
                        { "high elf", { "altmer", "highelf" } },
                        { "orc", { "orsimer" } },
                        { "orsimer", { "orc" } },
                    };
                std::vector<std::string> nameCandidates{ wanted };
                for (const auto& [word, aliases] : kRaceAliases) {
                    if (word == wanted) {
                        nameCandidates = aliases;
                        break;
                    }
                }
                // exact name/editorID match first, then substring - tried
                // for the requested word AND each alias in turn.
                for (const auto& candidate : nameCandidates) {
                    for (const auto* race : playable) {
                        if (Lower(race->name) == candidate ||
                            Lower(race->editorID) == candidate) {
                            if (candidate != wanted) {
                                a_out.notes.push_back(std::format(
                                    "identity.race: '{}' matched by name "
                                    "via alias '{}'", wanted, candidate));
                            }
                            return race;
                        }
                    }
                }
                for (const auto& candidate : nameCandidates) {
                    for (const auto* race : playable) {
                        if (Lower(race->editorID).find(candidate) != std::string::npos ||
                            Lower(race->name).find(candidate) != std::string::npos) {
                            if (candidate != wanted) {
                                a_out.notes.push_back(std::format(
                                    "identity.race: '{}' matched by name "
                                    "via alias '{}'", wanted, candidate));
                            }
                            return race;
                        }
                    }
                }
                a_out.unresolved.push_back({ "identity.race",
                    std::format("no playable race matches '{}'", *a_requested) });
            }

            // deterministic fallback: NordRace if present, else first by id
            for (const auto* race : playable) {
                if (race->editorID == "NordRace") {
                    a_out.notes.push_back("race fallback: NordRace");
                    return race;
                }
            }
            a_out.notes.push_back("race fallback: " + playable.front()->editorID);
            return playable.front();
        }

        // Whole-token match, not raw substring: editorIDs are camelCase
        // concatenations with no delimiters ("BnPfemaletentaclered"), so a
        // naive haystack.find(keyword) lets an unrelated word hijack a pick
        // whenever it happens to appear as a substring - confirmed 2026-08-10
        // (D032): the keyword "red" matched inside
        // "tentaclered" (an unrelated eye texture) and, on the resulting
        // score tie, won over the correct "FemaleEyesDarkElfRed" purely by
        // alphabetically-lower formIdentifier. Tokenizing with the SAME
        // camelCase/digit-boundary rule ParserVocab already uses to build
        // the vocabulary (so a keyword is only ever a token this scheme
        // could have produced) rejects "tentaclered" (no case boundary
        // before "red" - one opaque lowercase token) while still accepting
        // "ElfRed" (case boundary before "R" - splits into "elf"+"red").
        int KeywordScore(const HeadPartEntry& a_part, const std::vector<std::string>& a_keywords)
        {
            const auto haystackTokensVec =
                ParserVocab::Tokenize(a_part.editorID + " " + a_part.name);
            // K10b E2: compared in canonical form (ParserVocab::Canon), so
            // "wavy" scores "_BDO_Wavey" and "scars" scores "Scar00". Whole
            // tokens still: Canon is a spelling variant, not a prefix match.
            std::set<std::string> haystackTokens;
            for (const auto& token : haystackTokensVec) {
                haystackTokens.insert(ParserVocab::Canon(token));
            }
            int score = 0;
            for (const auto& keyword : a_keywords) {
                const auto lowered = Lower(keyword);
                if (lowered.empty()) {
                    continue;
                }
                const auto canonical = ParserVocab::Canon(lowered);
                bool hit = haystackTokens.contains(canonical);
                // A multi-word phrase ("very long") is never itself a single
                // token, so it scored zero while a stray color word
                // hijacked the pick (T011). Fall back to any single word of
                // the phrase matching a whole token.
                if (!hit && lowered.find(' ') != std::string::npos) {
                    std::size_t start = 0;
                    while (start < lowered.size() && !hit) {
                        const auto end = lowered.find(' ', start);
                        const auto word = lowered.substr(start,
                            end == std::string::npos ? std::string::npos
                                                     : end - start);
                        hit = word.size() >= 3 &&
                              haystackTokens.contains(ParserVocab::Canon(word));
                        start = end == std::string::npos ? lowered.size()
                                                         : end + 1;
                    }
                }
                if (hit) {
                    ++score;
                }
            }
            return score;
        }

        // Hair length filter state for one PickPart run (hair slot only;
        // K10j, D115). Each candidate is measured by the first source that
        // knows it (YPS bank > measured table > name, Core/HairLength). One
        // OUT of the requested range or style is excluded; one IN range gets
        // a score bonus that outweighs any single stray name hit; one no
        // source knows stays neutral (never punished for missing data).
        struct HairLengthFilter
        {
            const HairBank::Bank*        bank{ nullptr };
            const Packs::PackSet*        packs{ nullptr };
            const HairBank::Request*     request{ nullptr };
            std::set<HairLength::Class>  wanted;
            // outcome counters for the caller's notes
            int inRange{ 0 };
            int inYps{ 0 };
            int inTable{ 0 };
            int inName{ 0 };
            int excluded{ 0 };
            int unknown{ 0 };
        };
        constexpr int kLengthMatchBonus = 2;

        // K10n E4 (D128): the slot's "show nothing" option, by either sign
        // FindBlankPart reads - the whole token "no"/"none" in the name, or
        // no mesh (D126).
        bool IsBlankPart(const HeadPartEntry& a_part)
        {
            if (a_part.meshless) {
                return true;
            }
            const auto tokens = ParserVocab::Tokenize(a_part.editorID + " " + a_part.name);
            return std::any_of(tokens.begin(), tokens.end(),
                [](const std::string& a_token) { return a_token == "no" || a_token == "none"; });
        }

        // Highest keyword score wins; ties break on formIdentifier so the
        // result never depends on catalog input order.
        // K10n E4 (D128): a_skippedBlank non-null = a part was ASKED for, so
        // the blank variant never competes; it counts the blanks left out.
        const HeadPartEntry* PickPart(const Catalog& a_catalog, PartType a_type, bool a_female,
            const std::string& a_raceIdentifier,
            const std::vector<std::string>& a_keywords, int& a_bestScore,
            HairLengthFilter* a_filter = nullptr,
            std::vector<PartCandidate>* a_ranked = nullptr,
            bool a_skipBlind = false,
            int* a_skippedBlank = nullptr)
        {
            const HeadPartEntry* best = nullptr;
            a_bestScore = 0;
            if (a_skippedBlank) {
                *a_skippedBlank = 0;
            }
            for (const auto& part : a_catalog.headParts) {
                if (part.type != a_type || part.extraPart || !part.playable) {
                    continue;
                }
                // K10h E3 (D110): a blind eye only when the text asks for it.
                if (a_skipBlind) {
                    const auto tokens = ParserVocab::Tokenize(part.editorID + " " + part.name);
                    if (std::find(tokens.begin(), tokens.end(), "blind") != tokens.end()) {
                        continue;
                    }
                }
                if (a_female ? !part.female : !part.male) {
                    continue;
                }
                // A part whose RNAM valid-race list exists but does not
                // include the resolved race would render wrong or not at
                // all - it is not a candidate. An empty list means
                // unrestricted or unknown (V016) and stays eligible.
                if (!part.validRaceIds.empty() &&
                    std::find(part.validRaceIds.begin(), part.validRaceIds.end(),
                        a_raceIdentifier) == part.validRaceIds.end()) {
                    continue;
                }
                if (a_skippedBlank && IsBlankPart(part)) {
                    ++*a_skippedBlank;
                    continue;
                }
                int bonus = 0;
                std::string length;
                if (a_filter) {
                    const auto measure = HairLength::MeasureOf(a_filter->bank, a_filter->packs, part);
                    switch (HairLength::FitOf(measure, *a_filter->request, a_filter->wanted)) {
                    case HairLength::Fit::kIn:
                        ++a_filter->inRange;
                        ++(measure.source == HairLength::Source::kYps     ? a_filter->inYps
                           : measure.source == HairLength::Source::kTable ? a_filter->inTable
                                                                          : a_filter->inName);
                        bonus = kLengthMatchBonus;
                        break;
                    case HairLength::Fit::kOut:
                        ++a_filter->excluded;
                        continue;
                    case HairLength::Fit::kUnknown:
                        ++a_filter->unknown;
                        break;
                    }
                    length = measure.Describe();
                }
                const int score = KeywordScore(part, a_keywords) + bonus;
                if (a_ranked) {
                    a_ranked->push_back({ part.formIdentifier, part.editorID, score, length });
                }
                if (!best || score > a_bestScore ||
                    (score == a_bestScore && part.formIdentifier < best->formIdentifier)) {
                    best = &part;
                    a_bestScore = score;
                }
            }
            if (a_ranked) {
                // Same order as the choice above (score, then formIdentifier),
                // so the first entry is always the part returned.
                std::sort(a_ranked->begin(), a_ranked->end(),
                    [](const PartCandidate& a_lhs, const PartCandidate& a_rhs) {
                        return a_lhs.score != a_rhs.score ? a_lhs.score > a_rhs.score
                                                          : a_lhs.formIdentifier < a_rhs.formIdentifier;
                    });
                if (a_ranked->size() > kPartCandidateCount) {
                    a_ranked->resize(kPartCandidateCount);
                }
            }
            return best;
        }

        // K10b E1: the slot's "show nothing" option. Same eligibility as
        // PickPart (type, playable, not an extra part, sex flag, RNAM valid
        // races), then the identifier must carry the whole token "no" or
        // "none" ("MarksMaleHumanoid00NoScar", "HumanBeard00NoBeard",
        // "KhajiitNoBeard"). Whole token, so "Nose" and "Nordic" never
        // qualify. Lowest formIdentifier wins a tie: input order never decides.
        // K10n (D126): a part with no mesh is a blank too (the vanilla
        // Marks*KhajiitScar00 / Marks*ArgonianScar00 have no "no" in the
        // name), but only when no named blank is eligible: a named blank
        // always wins, so races that already worked keep their part.
        // a_anyEligible (optional) says whether the race and sex has ANY
        // part of the slot at all.
        const HeadPartEntry* FindBlankPart(const Catalog& a_catalog, PartType a_type,
            bool a_female, const std::string& a_raceIdentifier, bool* a_anyEligible = nullptr)
        {
            const HeadPartEntry* named    = nullptr;
            const HeadPartEntry* meshless = nullptr;
            if (a_anyEligible) {
                *a_anyEligible = false;
            }
            for (const auto& part : a_catalog.headParts) {
                if (part.type != a_type || part.extraPart || !part.playable) {
                    continue;
                }
                if (a_female ? !part.female : !part.male) {
                    continue;
                }
                if (!part.validRaceIds.empty() &&
                    std::find(part.validRaceIds.begin(), part.validRaceIds.end(),
                        a_raceIdentifier) == part.validRaceIds.end()) {
                    continue;
                }
                if (a_anyEligible) {
                    *a_anyEligible = true;
                }
                const auto tokens = ParserVocab::Tokenize(part.editorID + " " + part.name);
                const bool blank = std::any_of(tokens.begin(), tokens.end(),
                    [](const std::string& a_token) { return a_token == "no" || a_token == "none"; });
                if (blank && (!named || part.formIdentifier < named->formIdentifier)) {
                    named = &part;
                }
                if (part.meshless && (!meshless || part.formIdentifier < meshless->formIdentifier)) {
                    meshless = &part;
                }
            }
            return named ? named : meshless;
        }

        const char* SlotName(PartType a_type)
        {
            switch (a_type) {
            case PartType::kFace: return "face";
            case PartType::kEyes: return "eyes";
            case PartType::kHair: return "hair";
            case PartType::kFacialHair: return "facial_hair";
            case PartType::kScar: return "scar";
            case PartType::kEyebrows: return "brows";
            case PartType::kMisc: return "mouth";
            default: return "extra";
            }
        }
    }

    // Design-content pools exposed so other pure modules (Core/RandomSpec)
    // can sample from EXACTLY what the resolver itself understands, without
    // duplicating the literal tables above - single source of truth stays
    // here. Union of the vanilla and extended rows of the packs flagged
    // "vocabulary" (the core pack), deduplicated (lip_fullness and mouth_height
    // appear in both). Empty when no pack is loaded.
    ComplexionKind ClassifyComplexion(const std::string& a_detailMap)
    {
        // File name only, lowercase, letters and digits only:
        // "Actors\Character\Female\FemaleHeadDetail_Age50.dds" ->
        // "femaleheaddetailage50".
        const auto slash = a_detailMap.find_last_of("\\/");
        std::string name = slash == std::string::npos ? a_detailMap
                                                      : a_detailMap.substr(slash + 1);
        if (const auto dot = name.rfind('.'); dot != std::string::npos) {
            name.resize(dot);
        }
        std::string stem;
        for (const char raw : name) {
            const auto c = static_cast<unsigned char>(raw);
            if (std::isalnum(c)) {
                stem.push_back(static_cast<char>(std::tolower(c)));
            }
        }
        if (stem.empty()) {
            return ComplexionKind::kUnknown;
        }
        const auto has = [&](const char* a_part) { return stem.find(a_part) != std::string::npos; };
        // Order matters: "age40rough" is medium before "rough" is few.
        if (has("frekle") || has("freckle")) {
            return ComplexionKind::kFreckles;
        }
        if (has("age50")) {
            return ComplexionKind::kMany;
        }
        if (has("age40")) {
            return ComplexionKind::kMedium;
        }
        if (has("rough")) {
            return ComplexionKind::kFew;
        }
        if (stem.ends_with("old")) {
            return ComplexionKind::kMany;  // KhajiitOld, ArgonianFemaleHeadOld
        }
        if (has("blankdetailmap")) {
            return ComplexionKind::kSmooth;
        }
        return ComplexionKind::kUnknown;
    }

    bool IsBlankHeadPart(const HeadPartEntry& a_part)
    {
        return IsBlankPart(a_part);
    }

    std::vector<std::string> KnownDescriptorNames()
    {
        return Packs::VocabularyDescriptors(Packs::RuntimePacks());
    }

    std::vector<std::string> KnownNamedColorNames()
    {
        std::vector<std::string> names;
        for (const auto& color : kNamedColors) {
            names.emplace_back(color.name);
        }
        return names;
    }

    std::vector<std::string> KnownSkinToneNames()
    {
        return { "pale", "fair", "medium", "tan", "dark" };
    }

    ResolvedFace Resolve(const AttrSpec::Spec& a_spec, const Catalog& a_catalog,
        const HairBank::Bank* a_hairBank, const Packs::PackSet* a_packs)
    {
        ResolvedFace out;
        out.morphs.fill(0.0f);
        out.morphs[18] = FLT_MAX;  // engine kUnk slot, corpus convention
        out.presets.fill(0xFFFFFFFFu);

        for (const auto& warning : a_spec.parseWarnings) {
            out.notes.push_back("spec: " + warning);
        }
        out.unmatched = a_spec.unmatched;

        // ------------------------------------------------------------ identity
        if (!a_spec.sex) {
            out.notes.push_back("sex default: female");
        }
        out.female = !a_spec.sex || Lower(*a_spec.sex) != "male";
        out.weight = a_spec.weight ? std::clamp(*a_spec.weight, 0.0, 100.0) : 50.0;

        const RaceEntry* race =
            PickRace(a_spec.race ? &*a_spec.race : nullptr, a_catalog, out);
        if (!race) {
            out.unresolved.push_back({ "identity.race", "catalog has no playable race" });
            return out;
        }
        out.raceIdentifier = race->formIdentifier;
        out.raceEditorID   = race->editorID;
        const RaceSexData& sexData = out.female ? race->female : race->male;

        // ------------------------------------------------------------ shape
        // descriptors first, explicit axes afterwards (axes win on conflict).
        // A descriptor may contribute to vanilla morphs, to extended sliders
        // (presence-gated), or both; it is unknown only if NEITHER table has
        // it.
        const Packs::PackSet& packSet = a_packs ? *a_packs : Packs::RuntimePacks();
        const auto active = Packs::Activate(packSet, a_catalog, sexData, out.female);
        if (!active.contributing.empty()) {
            std::string names;
            for (const auto& pack : active.contributing) {
                names += (names.empty() ? "" : ", ") + pack;
            }
            out.notes.push_back("packs active: " + names);
        }

        struct Accum
        {
            double      value{ 0.0 };
            double      limit{ 0.0 };
            std::string origin;
        };
        std::map<std::string, Accum> customAccum;

        // Layer 1: installed sliders no active pack covers, indexed by their
        // token key. Built only when the spec has descriptors to resolve.
        std::map<std::string, std::vector<std::string>> tokenIndex;
        if (!a_spec.descriptors.empty()) {
            for (const auto& slider : sexData.extendedSliders) {
                if (active.CoversSlider(slider) || active.IsKnown(slider)) {
                    continue;
                }
                if (const auto key = Packs::SliderTokenKey(slider); !key.empty()) {
                    tokenIndex[key].push_back(slider);
                }
            }
        }

        for (const auto& [name, value] : a_spec.descriptors) {
            const bool hasVanilla = active.HasVanilla(name);
            const bool hasExtended = active.HasExtended(name);
            if (!hasVanilla && !hasExtended) {
                out.unresolved.push_back({ "shape.descriptors." + name,
                    packSet.Loaded() ? "unknown descriptor"
                                     : "no descriptor pack loaded (Data/SKSE/Plugins/Likeness/packs)" });
                continue;
            }
            if (hasVanilla) {
                for (const auto& row : active.vanilla) {
                    if (row.descriptor != name) {
                        continue;
                    }
                    auto& slot = out.morphs[row.axis];
                    slot = static_cast<float>(std::clamp(
                        static_cast<double>(slot) + value * row.weight, -1.0, 1.0));
                    out.morphSet[row.axis] = true;
                }
            }
            int emitted = 0;
            if (hasExtended) {
                for (const auto& row : active.extended) {
                    if (row.descriptor != name) {
                        continue;
                    }
                    if (!sexData.HasExtendedSlider(row.slider)) {
                        continue;  // never reference a slider that is not installed
                    }
                    auto& accum = customAccum[row.slider];
                    accum.value += value * row.scale;
                    accum.limit  = row.limit;
                    accum.origin = row.origin;
                    ++emitted;
                }
            }
            // Layer 1 (B6): a slider no pack covers, whose name is the same
            // token set as this descriptor. Conservative scale and limit.
            if (const auto key = Packs::DescriptorTokenKey(name); !key.empty()) {
                if (const auto hit = tokenIndex.find(key); hit != tokenIndex.end()) {
                    for (const auto& slider : hit->second) {
                        auto& accum = customAccum[slider];
                        accum.value += value * Packs::kTokenScale;
                        accum.limit  = Packs::kTokenLimit;
                        accum.origin = Packs::kOriginToken;
                        ++emitted;
                        out.notes.push_back(std::format(
                            "slider {} matched descriptor {} by name tokens "
                            "(estimated, conservative scale)", slider, name));
                    }
                }
            }
            if (hasExtended) {
                if (emitted == 0) {
                    if (!hasVanilla) {
                        out.unresolved.push_back({ "shape.descriptors." + name,
                            "needs extended RaceMenu sliders (CME/EFM) that are "
                            "not installed for this race and sex" });
                    } else {
                        out.notes.push_back(std::format(
                            "descriptor {}: extended sliders not installed, "
                            "vanilla morphs only", name));
                    }
                }
            }
        }
        for (const auto& [slider, accum] : customAccum) {
            // A pack's limit row (per ecosystem and sex) replaces the limit
            // of the descriptor row; a missing row keeps it.
            double limit = accum.limit;
            if (const auto over = active.limits.find(slider); over != active.limits.end()) {
                limit = over->second.limit;
            }
            // Soft saturation (L1 item 3): limit * tanh(x / limit) is
            // monotonic and bounded by the limit, so several extreme
            // descriptors no longer pile up on the same hard ceiling.
            const double saturated = limit > 0.0 ? limit * std::tanh(accum.value / limit) : 0.0;
            if (saturated != 0.0) {
                ResolvedCustomMorph morph;
                morph.slider    = slider;
                morph.value     = saturated;
                morph.origin    = accum.origin;
                morph.estimated = accum.origin == Packs::kOriginToken;
                morph.atLimit   = std::fabs(accum.value) > limit;
                out.customMorphs.push_back(std::move(morph));
            }
        }
        for (const auto& [name, value] : a_spec.axes) {
            const int axis = AxisIndex(name);
            if (axis < 0) {
                out.unresolved.push_back({ "shape.axes." + name, "unknown axis" });
                continue;
            }
            if (out.morphs[axis] != 0.0f) {
                out.notes.push_back(std::format("axis {} overrides descriptor contribution", name));
            }
            out.morphs[axis] = static_cast<float>(std::clamp(value, -1.0, 1.0));
            out.morphSet[axis] = true;
        }

        // ------------------------------------------------------------ head parts
        // Race defaults first: face, mouth and anything else the race carries
        // that the spec does not address gets picked up as-is.
        struct SlotPlan
        {
            PartType    type;
            const char* specKey;   // key in spec.parts, or nullptr
            bool        mandatory; // fall back to race default when unmatched
        };
        constexpr std::array<SlotPlan, 5> kSlotPlans = { {
            { PartType::kHair, "hair", true },
            { PartType::kEyes, "eyes", true },
            { PartType::kEyebrows, "brows", true },
            { PartType::kScar, "scar", false },
            { PartType::kFacialHair, "facial_hair", false },
        } };

        // index race defaults by type
        std::vector<const HeadPartEntry*> defaults;
        for (const auto& id : sexData.defaultHeadPartIds) {
            if (const auto* part = a_catalog.FindHeadPart(id)) {
                defaults.push_back(part);
            }
        }
        const auto defaultOfType = [&](PartType a_type) -> const HeadPartEntry* {
            for (const auto* part : defaults) {
                if (part->type == a_type) {
                    return part;
                }
            }
            return nullptr;
        };

        // face + mouth (and any other default type not covered by slot plans)
        for (const auto* part : defaults) {
            const bool planned = std::any_of(kSlotPlans.begin(), kSlotPlans.end(),
                [&](const SlotPlan& a_plan) { return a_plan.type == part->type; });
            if (!planned) {
                out.headParts.push_back({ SlotName(part->type), part->formIdentifier,
                    part->editorID, "race-default" });
            }
        }

        for (const auto& plan : kSlotPlans) {
            const auto request = a_spec.parts.find(plan.specKey);
            const bool requested = request != a_spec.parts.end() &&
                                   !request->second.keywords.empty();

            // K10b E1: "no scars" / "clean shaven". "No scar" is an OPTION of
            // the slot (a head part of its own, the one RaceMenu writes into
            // the preset), not the absence of one, so the catalog's blank
            // variant for this race and sex goes in. Never "drop the part":
            // with no blank found the slot is reported, not emptied.
            if (request != a_spec.parts.end() && request->second.remove) {
                if (plan.mandatory) {
                    out.notes.push_back(std::format(
                        "parts.{}: remove is only for scar and facial_hair - ignored",
                        plan.specKey));
                } else {
                    bool slotExists = false;
                    if (const auto* blank = FindBlankPart(a_catalog, plan.type,
                            out.female, out.raceIdentifier, &slotExists)) {
                        out.headParts.push_back({ plan.specKey, blank->formIdentifier,
                            blank->editorID, "blank" });
                        out.removed.push_back(plan.specKey);
                    } else if (!slotExists) {
                        // K10n (D127): the race and sex has no part of this
                        // slot at all (Argonian beard, Khajiit woman's
                        // beard): nothing to remove, nothing to warn about.
                        out.notes.push_back(std::format(
                            "parts.{}: this race and sex has no {} - nothing to remove",
                            plan.specKey, plan.specKey));
                    } else {
                        out.unresolved.push_back({ std::string("parts.") + plan.specKey,
                            "no blank variant in the catalog for this race and sex - "
                            "the part was not removed" });
                    }
                    continue;
                }
            }

            // K10q (D133): "with a scar" / "with a beard", no style word.
            // Keywords, when present, decide as before; remove was handled.
            const bool show = request != a_spec.parts.end() && request->second.show &&
                              !requested && !request->second.remove;
            if (show && plan.mandatory) {
                out.notes.push_back(std::format(
                    "parts.{}: show is only for scar and facial_hair - ignored",
                    plan.specKey));
            }

            if (plan.type == PartType::kFacialHair && (requested || show) && out.female) {
                out.unresolved.push_back({ "parts.facial_hair",
                    "facial hair not applicable to a female character" });
                continue;
            }

            if (show && !plan.mandatory) {
                // K10q (D133): any part of the slot that shows, for the race
                // and sex. No keyword scores, so the ranked list is in
                // formIdentifier order and parts.<slot>.pick (Next) walks it.
                // The character's own showing part is kept by Core/KeepCurrent.
                int                        score        = 0;
                int                        skippedBlank = 0;
                std::vector<PartCandidate> ranked;
                const auto* pick = PickPart(a_catalog, plan.type, out.female,
                    out.raceIdentifier, {}, score, nullptr, &ranked, false, &skippedBlank);
                if (!pick) {
                    out.unresolved.push_back({ std::string("parts.") + plan.specKey,
                        skippedBlank > 0
                            ? std::format("this race and sex has no {} to show, only the blank "
                                          "variant - the part was not changed",
                                  plan.specKey)
                            : std::format("this race and sex has no {} to show - the part "
                                          "was not changed",
                                  plan.specKey) });
                    continue;
                }
                int chosen = 0;
                if (request->second.pick && ranked.size() > 1) {
                    const auto index = static_cast<std::size_t>(*request->second.pick) % ranked.size();
                    const auto it = std::find_if(a_catalog.headParts.begin(),
                        a_catalog.headParts.end(), [&](const HeadPartEntry& a_part) {
                            return a_part.formIdentifier == ranked[index].formIdentifier;
                        });
                    if (index != 0 && it != a_catalog.headParts.end()) {
                        pick   = &*it;
                        chosen = static_cast<int>(index);
                    }
                }
                out.notes.push_back(std::format(
                    "parts.{}: asked to show one - {} ({} of {} that show, blank left out)",
                    plan.specKey, pick->editorID, chosen + 1, ranked.size()));
                out.headParts.push_back({ plan.specKey, pick->formIdentifier,
                    pick->editorID, "asked-to-show", std::move(ranked), chosen });
                continue;
            }

            if (requested) {
                // Color words leak into hair keywords no matter what the
                // llm prompt says (T011: "black" outscored "very long" and
                // picked a short black-named style). Hair color is
                // colors.hair's channel - a named color word never helps
                // pick a STYLE, so it is dropped before scoring. Eyes keep
                // color words on purpose (eye color IS the part choice).
                std::vector<std::string> keywords = request->second.keywords;
                if (plan.type == PartType::kHair) {
                    std::erase_if(keywords, [&](const std::string& a_word) {
                        if (!ParseColorWord(a_word)) {
                            return false;
                        }
                        out.notes.push_back(std::format(
                            "parts.hair: color word '{}' ignored for style "
                            "matching (colors.hair is the color channel)",
                            a_word));
                        return true;
                    });
                }
                // YPS hair bank (the backlog B2, runtime-read variant):
                // when the player has the ypsFashion banks installed,
                // length/style phrases in the keywords become a curated
                // stage/category constraint instead of hopeless substring
                // material ("shoulder length" is no asset's name). No bank
                // = this whole block is skipped and behavior is unchanged.
                // K10j (D115): without the bank the length phrases still act,
                // measured by the shipped table or, last, by the hair's name.
                // Style phrases need the bank; without it they stay name
                // material, as before.
                const bool bankLoaded = a_hairBank && a_hairBank->Loaded();
                HairBank::Request bankRequest;
                std::vector<std::string> unfiltered;
                if (plan.type == PartType::kHair) {
                    unfiltered = keywords;
                    bankRequest = HairBank::ExtractRequest(keywords, out.notes, bankLoaded);
                }

                int score = 0;
                const HeadPartEntry* pick = nullptr;
                std::vector<PartCandidate> ranked;
                bool lengthUnserved = false;
                int  skippedBlank   = 0;
                if (bankRequest.Active()) {
                    std::string constraint;
                    for (const auto& phrase : bankRequest.phrases) {
                        constraint += (constraint.empty() ? "'" : ", '") +
                                      phrase + "'";
                    }
                    HairLengthFilter filter{ bankLoaded ? a_hairBank : nullptr, &packSet,
                        &bankRequest };
                    if (bankRequest.HasLength()) {
                        filter.wanted = HairLength::ClassesForStages(bankRequest.minStage,
                            bankRequest.maxStage);
                        constraint += std::format(" ({})", HairLength::ClassList(filter.wanted));
                    }

                    pick = PickPart(a_catalog, plan.type, out.female,
                        out.raceIdentifier, keywords, score, &filter, &ranked);
                    if (filter.inRange > 0) {
                        out.notes.push_back(std::format(
                            "parts.hair: hair length filter {} - {} candidate(s) in "
                            "range (YPS {}, table {}, name {}), {} excluded, {} with "
                            "no length data kept neutral",
                            constraint, filter.inRange, filter.inYps, filter.inTable,
                            filter.inName, filter.excluded, filter.unknown));
                        if (pick && HairLength::FitOf(HairLength::MeasureOf(filter.bank,
                                                          filter.packs, *pick),
                                        bankRequest, filter.wanted) != HairLength::Fit::kIn) {
                            out.notes.push_back(std::format(
                                "parts.hair: '{}' won by name score, not by its length",
                                pick->editorID));
                        }
                    } else {
                        // Nothing installed for this race and sex is known
                        // to fit: the constraint is dropped and the original
                        // keywords get the plain name matching. The miss is
                        // said in the result (D112), with the class.
                        out.notes.push_back(std::format(
                            "parts.hair: hair length filter covers no installed style "
                            "for {} - falling back to name matching",
                            constraint));
                        if (bankRequest.HasLength()) {
                            lengthUnserved = true;
                            std::string asked;
                            for (const auto& phrase : bankRequest.phrases) {
                                asked += (asked.empty() ? "'" : ", '") + phrase + "'";
                            }
                            out.unresolved.push_back({ "parts.hair",
                                std::format("no installed hairstyle for this race and sex is "
                                            "known to be {} (asked {}; {} with no length data)",
                                    HairLength::ClassList(filter.wanted), asked,
                                    filter.unknown) });
                        }
                        score = 0;
                        ranked.clear();
                        pick = PickPart(a_catalog, plan.type, out.female,
                            out.raceIdentifier, unfiltered, score, nullptr, &ranked);
                    }
                } else {
                    // K10h E3 (D110): "blue eyes" means two working eyes. A
                    // variant with "blind" in its name competes only when a
                    // keyword says blind; Random (base new) is left as it was.
                    const bool skipBlind = plan.type == PartType::kEyes &&
                        !a_spec.newFace &&
                        std::none_of(keywords.begin(), keywords.end(),
                            [](const std::string& a_word) {
                                return ParserVocab::Canon(Lower(a_word)) == "blind";
                            });
                    // K10n E4 (D128): "with a scar", "a beard" ask for a part
                    // that shows; the blank variant never answers them.
                    const bool askedToShow = plan.type == PartType::kScar ||
                                             plan.type == PartType::kFacialHair;
                    pick = PickPart(a_catalog, plan.type, out.female,
                        out.raceIdentifier, keywords, score, nullptr, &ranked, skipBlind,
                        askedToShow ? &skippedBlank : nullptr);
                }
                if (pick && score > 0) {
                    // "Next match" (K7 E3): spec parts.<slot>.pick chooses among
                    // the ranked candidates that scored, in rank order, and
                    // wraps. 0 or absent = the best one, as always.
                    int chosen = 0;
                    if (request->second.pick) {
                        const auto scored = static_cast<std::size_t>(std::count_if(
                            ranked.begin(), ranked.end(),
                            [](const PartCandidate& a_candidate) { return a_candidate.score > 0; }));
                        if (scored > 1) {
                            const auto index = static_cast<std::size_t>(*request->second.pick) % scored;
                            const auto it = std::find_if(a_catalog.headParts.begin(),
                                a_catalog.headParts.end(), [&](const HeadPartEntry& a_part) {
                                    return a_part.formIdentifier == ranked[index].formIdentifier;
                                });
                            if (index != 0 && it != a_catalog.headParts.end()) {
                                pick   = &*it;
                                chosen = static_cast<int>(index);
                                out.notes.push_back(std::format(
                                    "parts.{}: match {} of {} chosen (pick {})",
                                    plan.specKey, index + 1, scored, *request->second.pick));
                            }
                        }
                    }
                    out.headParts.push_back({ plan.specKey, pick->formIdentifier,
                        pick->editorID, "keyword-match", std::move(ranked), chosen });
                    continue;
                }
                if (!plan.mandatory) {
                    if (!pick && skippedBlank > 0) {
                        // K10n E4 (D128): only the blank serves this race and
                        // sex - nothing to show, so the part is not changed.
                        out.unresolved.push_back({ std::string("parts.") + plan.specKey,
                            std::format("this race and sex has no {} to show, only the blank "
                                        "variant - the part was not changed",
                                plan.specKey) });
                        continue;
                    }
                    out.unresolved.push_back({ std::string("parts.") + plan.specKey,
                        "no catalog match for the requested keywords" });
                    continue;
                }
                out.notes.push_back(std::format(
                    "parts.{}: no keyword match, falling back to the race default", plan.specKey));
                // K10h E4 (D112): a word the parser understood and nothing
                // installed could serve is said in the result, in player
                // words, never only in the technical notes.
                // The bank pass takes its phrases out of `keywords`; the
                // unfiltered copy still has them.
                // K10j: a length the filter could not serve already has its
                // own line; only the other words are reported here.
                const auto& asked = lengthUnserved || unfiltered.empty() ? keywords : unfiltered;
                if (!asked.empty()) {
                    std::string words;
                    for (const auto& word : asked) {
                        words += (words.empty() ? "'" : ", '") + word + "'";
                    }
                    const char* noun = plan.type == PartType::kHair ? "hairstyle"
                                     : plan.type == PartType::kEyes ? "eyes"
                                                                    : "eyebrows";
                    out.unresolved.push_back({ std::string("parts.") + plan.specKey,
                        std::format("no installed {} is named or labeled {}", noun, words) });
                }
            }

            if (plan.mandatory) {
                if (const auto* fallback = defaultOfType(plan.type)) {
                    out.headParts.push_back({ plan.specKey, fallback->formIdentifier,
                        fallback->editorID, "race-default" });
                } else if (requested) {
                    out.unresolved.push_back({ std::string("parts.") + plan.specKey,
                        "no keyword match and the race has no default part of this type" });
                }
                // not requested + no race default: nothing to add, quietly -
                // the race genuinely has no such slot (e.g. some beast races)
            }
        }

        // A slot key the plans do not know ("lips", "nose"...) used to
        // vanish without a trace (T011: the llm invented parts.lips and
        // nobody could tell from the log why nothing happened).
        for (const auto& [slot, ignored] : a_spec.parts) {
            const bool known = std::any_of(kSlotPlans.begin(), kSlotPlans.end(),
                [&](const SlotPlan& a_plan) { return slot == a_plan.specKey; });
            if (!known) {
                out.notes.push_back(std::format(
                    "parts.{}: unknown slot, ignored (valid: hair, eyes, "
                    "brows, scar, facial_hair)", slot));
            }
        }

        // ------------------------------------------------------------ hair color
        if (a_spec.hairColor) {
            std::vector<const ColorEntry*> pool;
            for (const auto& id : sexData.hairColorIds) {
                if (const auto* color = a_catalog.FindColor(id)) {
                    pool.push_back(color);
                }
            }
            std::sort(pool.begin(), pool.end(),
                [](const ColorEntry* a_lhs, const ColorEntry* a_rhs) {
                    return a_lhs->formIdentifier < a_rhs->formIdentifier;
                });
            if (pool.empty()) {
                out.unresolved.push_back({ "colors.hair", "race has no hair colors in the catalog" });
            } else {
                const auto wanted = Lower(*a_spec.hairColor);
                const ColorEntry* pick = nullptr;

                // 1) name match (vanilla CLFM RGB values are multiply-dark,
                //    so name beats RGB distance - the attribute spec 2.5).
                //    Player color words rarely match the conservative CLFM
                //    names - vanilla sells "red" hair as Auburn - and the
                //    RGB fallback against a multiply-dark pool picks
                //    something perceptually wrong (T011: "red" resolved to
                //    Bright Blond). Each word tries its aliases by name
                //    before RGB distance gets a say.
                static const std::vector<
                    std::pair<std::string, std::vector<std::string>>>
                    kHairColorAliases{
                        { "red", { "red", "auburn", "ginger", "copper" } },
                        { "ginger", { "ginger", "red", "auburn", "copper" } },
                        { "auburn", { "auburn", "red" } },
                        { "blonde", { "blonde", "blond", "golden" } },
                        { "blond", { "blond", "golden" } },
                        { "grey", { "grey", "gray", "silver", "white" } },
                        { "gray", { "gray", "grey", "silver", "white" } },
                        { "white", { "white", "silver", "grey", "gray" } },
                        { "black", { "black", "raven", "ebony" } },
                        { "brown", { "brown", "brunette", "chestnut" } },
                    };
                std::vector<std::string> nameCandidates{ wanted };
                for (const auto& [word, aliases] : kHairColorAliases) {
                    if (word == wanted) {
                        nameCandidates = aliases;
                        break;
                    }
                }
                // K10h E3 (D110): the exact name first ("dark blond" ->
                // "Dark Blond"), then any name that contains the word.
                // K10o (D132): vanilla has no hair color named just "Blond"
                // (Platinum, Bright, Honey, Light and Dark Blond), so with
                // more than one name containing the word the one nearest
                // (RgbDistance) to the color the word itself names wins -
                // the alias's own RGB, else the asked word's. Without a
                // reference RGB, or with one candidate, the first by
                // formIdentifier, as before.
                for (const auto& candidate : nameCandidates) {
                    for (const auto* color : pool) {
                        if (Lower(color->name) == candidate) {
                            pick = color;
                            break;
                        }
                    }
                    if (!pick) {
                        std::vector<const ColorEntry*> contains;
                        for (const auto* color : pool) {
                            if (Lower(color->name).find(candidate) != std::string::npos) {
                                contains.push_back(color);
                            }
                        }
                        auto reference = ParseColorWord(candidate);
                        if (!reference) {
                            reference = ParseColorWord(wanted);
                        }
                        if (contains.size() > 1 && reference) {
                            std::vector<double> distances;
                            double bestDistance = 0.0;
                            for (const auto* color : contains) {
                                const double distance = RgbDistance(*reference, color->rgb);
                                distances.push_back(distance);
                                if (!pick || distance < bestDistance) {
                                    pick = color;
                                    bestDistance = distance;
                                }
                            }
                            std::string list;
                            for (std::size_t i = 0; i < contains.size(); ++i) {
                                list += std::format("{}{}={:.1f}", list.empty() ? "" : " | ",
                                    contains[i]->name, distances[i]);
                            }
                            out.notes.push_back(std::format(
                                "colors.hair: no name is exactly '{}'; nearest to #{:06X} "
                                "among {} names containing it: {} ({}); candidates: {}",
                                candidate, *reference, contains.size(), pick->name,
                                pick->formIdentifier, list));
                        } else if (!contains.empty()) {
                            pick = contains.front();
                        }
                    }
                    if (pick) {
                        if (candidate != wanted) {
                            out.notes.push_back(std::format(
                                "colors.hair: '{}' matched by name via "
                                "alias '{}'", wanted, candidate));
                        }
                        break;
                    }
                }
                // 2) explicit or named RGB -> nearest
                if (!pick) {
                    if (const auto target = ParseColorWord(*a_spec.hairColor)) {
                        double bestDistance = 0.0;
                        for (const auto* color : pool) {
                            const double distance = RgbDistance(*target, color->rgb);
                            if (!pick || distance < bestDistance) {
                                pick = color;
                                bestDistance = distance;
                            }
                        }
                        out.notes.push_back("colors.hair: matched by nearest RGB");
                    }
                }
                if (pick) {
                    out.hairColorIdentifier = pick->formIdentifier;
                    out.hairColorRGB        = pick->rgb;
                    out.hairColorName       = pick->name;
                } else {
                    out.unresolved.push_back({ "colors.hair",
                        std::format("'{}' matches no hair color of this race", *a_spec.hairColor) });
                }
            }
        }

        // ------------------------------------------------------------ tints
        const auto tintByType = [&](const std::string& a_typeName)
            -> std::optional<std::pair<std::int64_t, const TintEntry*>> {
            for (std::size_t i = 0; i < sexData.tints.size(); ++i) {
                if (sexData.tints[i].typeName == a_typeName) {
                    return std::make_pair(static_cast<std::int64_t>(i), &sexData.tints[i]);
                }
            }
            return std::nullopt;
        };
        const auto tintByTextureKeywords = [&](const std::vector<std::string>& a_keywords,
                                                const std::vector<std::string>& a_typeFilter)
            -> std::optional<std::pair<std::int64_t, const TintEntry*>> {
            std::optional<std::pair<std::int64_t, const TintEntry*>> best;
            int bestScore = 0;
            for (std::size_t i = 0; i < sexData.tints.size(); ++i) {
                const auto& tint = sexData.tints[i];
                if (!a_typeFilter.empty() &&
                    std::find(a_typeFilter.begin(), a_typeFilter.end(), tint.typeName) ==
                        a_typeFilter.end()) {
                    continue;
                }
                const auto haystack = Lower(tint.texture);
                int score = 0;
                for (const auto& keyword : a_keywords) {
                    if (!keyword.empty() && haystack.find(Lower(keyword)) != std::string::npos) {
                        ++score;
                    }
                }
                if (score > bestScore) {
                    best = std::make_pair(static_cast<std::int64_t>(i), &tint);
                    bestScore = score;
                }
            }
            return best;
        };

        // skin tone: always emitted when the race has one (color = requested
        // or the race default), full alpha as in the corpus
        if (const auto skin = tintByType("SkinTone")) {
            std::uint32_t rgb = skin->second->defaultRGB;
            if (a_spec.skinColor) {
                const auto lower = Lower(*a_spec.skinColor);
                if (const auto explicitRgb = ParseColorWord(*a_spec.skinColor);
                    explicitRgb && lower.front() == '#') {
                    rgb = *explicitRgb;
                } else if (lower == "pale") {
                    rgb = ScaleLightness(rgb, 0.25);
                } else if (lower == "fair") {
                    rgb = ScaleLightness(rgb, 0.10);
                } else if (lower == "medium") {
                    // race default as-is
                } else if (lower == "tan") {
                    rgb = ScaleLightness(rgb, -0.15);
                } else if (lower == "dark") {
                    rgb = ScaleLightness(rgb, -0.35);
                } else {
                    out.unresolved.push_back({ "colors.skin",
                        std::format("unknown skin tone '{}'", *a_spec.skinColor) });
                }
            }
            out.tints.push_back({ skin->first, skin->second->texture,
                WithAlpha(rgb, 1.0), "skin" });
        } else if (a_spec.skinColor) {
            out.unresolved.push_back({ "colors.skin", "race has no SkinTone tint layer" });
        }

        struct TintPlan
        {
            const char* category;
            const char* typeName;
            bool        isMark;  // lives in spec.marks instead of spec.makeup
        };
        constexpr std::array<TintPlan, 6> kTintPlans = { {
            { "lips", "LipColor", false },
            { "cheeks", "CheekColor", false },
            { "eyeliner", "Eyeliner", false },
            { "eyesocket_upper", "EyeSocketUpper", false },
            { "eyesocket_lower", "EyeSocketLower", false },
            { "dirt", "Dirt", true },
        } };
        for (const auto& plan : kTintPlans) {
            const auto& source = plan.isMark ? a_spec.marks : a_spec.makeup;
            const auto request = source.find(plan.category);
            if (request == source.end() || request->second.intensity <= 0.0) {
                continue;
            }
            const auto where = std::format("{}.{}", plan.isMark ? "marks" : "makeup", plan.category);
            const auto tint = tintByType(plan.typeName);
            if (!tint) {
                out.unresolved.push_back({ where,
                    std::format("race has no {} tint layer", plan.typeName) });
                continue;
            }
            std::uint32_t rgb = tint->second->defaultRGB;
            if (request->second.color) {
                if (const auto parsed = ParseColorWord(*request->second.color)) {
                    rgb = *parsed;
                } else {
                    out.unresolved.push_back({ where + ".color",
                        std::format("unknown color '{}'", *request->second.color) });
                }
            }
            out.tints.push_back({ tint->first, tint->second->texture,
                WithAlpha(rgb, request->second.intensity), plan.category });
        }

        // freckles: any type, texture keyword
        if (const auto request = a_spec.marks.find("freckles");
            request != a_spec.marks.end() && request->second.intensity > 0.0) {
            if (const auto tint = tintByTextureKeywords({ "freckle" }, {})) {
                std::uint32_t rgb = tint->second->defaultRGB;
                if (request->second.color) {
                    if (const auto parsed = ParseColorWord(*request->second.color)) {
                        rgb = *parsed;
                    }
                }
                out.tints.push_back({ tint->first, tint->second->texture,
                    WithAlpha(rgb, request->second.intensity), "freckles" });
            } else {
                out.unresolved.push_back({ "marks.freckles",
                    "race has no freckle tint texture" });
            }
        }

        // warpaint: Paint/None types, spec keywords against the texture path
        // (kept last so the tint list order stays stable)
        if (const auto request = a_spec.marks.find("warpaint");
            request != a_spec.marks.end() && request->second.intensity > 0.0) {
            auto keywords = request->second.keywords;
            if (keywords.empty()) {
                keywords = { "warpaint" };
            }
            if (const auto tint = tintByTextureKeywords(keywords, { "Paint", "None" })) {
                std::uint32_t rgb = tint->second->defaultRGB;
                if (request->second.color) {
                    if (const auto parsed = ParseColorWord(*request->second.color)) {
                        rgb = *parsed;
                    }
                }
                out.tints.push_back({ tint->first, tint->second->texture,
                    WithAlpha(rgb, request->second.intensity), "warpaint" });
            } else {
                out.unresolved.push_back({ "marks.warpaint",
                    "no Paint/None tint texture matches the requested keywords" });
            }
        }

        // ------------------------------------------------------ complexion
        // K10h E1/E2 (D109): an age word, or freckles, choose the race's
        // Complexion (its face texture set list for this sex) by what the
        // detail map shows, never by position in the list. No age word and
        // no freckles = nothing chosen here, and Core/KeepCurrent keeps the
        // character's own. Random (base new) is left as it was.
        if (!a_spec.newFace) {
            const auto firstOfKind = [&](ComplexionKind a_kind)
                -> const CatalogModel::FaceTextureEntry* {
                for (const auto& face : sexData.faceTextures) {
                    if (ClassifyComplexion(face.detailMap) == a_kind) {
                        return &face;
                    }
                }
                return nullptr;
            };
            const char* raceLabel = race->name.empty() ? race->editorID.c_str()
                                                       : race->name.c_str();
            const char* sexLabel  = out.female ? "female" : "male";

            if (a_spec.age) {
                const auto& age = *a_spec.age;
                const ComplexionKind kind = age == "young"     ? ComplexionKind::kSmooth
                                          : age == "middle"    ? ComplexionKind::kMedium
                                          : age == "weathered" ? ComplexionKind::kFew
                                                               : ComplexionKind::kMany;
                const char* look = kind == ComplexionKind::kSmooth ? "smooth skin"
                                 : kind == ComplexionKind::kMedium ? "medium wrinkles"
                                 : kind == ComplexionKind::kFew    ? "a few wrinkles"
                                                                   : "many wrinkles";
                if (const auto* face = firstOfKind(kind)) {
                    out.headTextureIdentifier = face->formIdentifier;
                    out.notes.push_back(std::format(
                        "complexion: '{}' -> {} ({})", age, face->formIdentifier,
                        face->detailMap));
                } else {
                    out.unresolved.push_back({ "identity.age",
                        std::format("the {} {} has no complexion with {} - "
                                    "the complexion was not changed",
                            raceLabel, sexLabel, look) });
                }
            }

            const auto freckles = a_spec.marks.find("freckles");
            if (freckles != a_spec.marks.end() && freckles->second.intensity > 0.0) {
                const auto* face = firstOfKind(ComplexionKind::kFreckles);
                if (out.headTextureIdentifier) {
                    // The age already took the complexion: freckles stay a
                    // tint (the tint pass above), and say so when there is
                    // none.
                    if (face) {
                        out.notes.push_back(
                            "complexion: the age word chose the complexion, so the "
                            "freckled one was not used");
                    }
                } else if (face) {
                    out.headTextureIdentifier = face->formIdentifier;
                    out.notes.push_back(std::format(
                        "complexion: freckles -> {} ({})", face->formIdentifier,
                        face->detailMap));
                    // Freckles came through the complexion: a missing freckle
                    // tint is no longer a failure.
                    std::erase_if(out.unresolved, [](const UnresolvedItem& a_item) {
                        return a_item.attribute == "marks.freckles";
                    });
                }
            }
        }

        // ------------------------------------------------------ .tri filter
        // An extended slider whose morphs only live in extension .tri files
        // that do not fit any chosen head part moves nothing (inferred skee64
        // behavior, VERIFY V024). Drop it instead of emitting dead data. The
        // pass needs the runtime builder's data; without it nothing changes.
        if (!a_catalog.morphIndex.hosts.empty() && !sexData.sliderMorphs.empty()) {
            std::vector<std::string> hostPaths;
            for (const auto& part : out.headParts) {
                if (const auto* entry = a_catalog.FindHeadPart(part.formIdentifier);
                    entry && !entry->chargenTri.empty()) {
                    hostPaths.push_back(entry->chargenTri);
                }
            }
            std::erase_if(out.customMorphs, [&](const ResolvedCustomMorph& a_morph) {
                const auto morphs = sexData.sliderMorphs.find(a_morph.slider);
                if (morphs == sexData.sliderMorphs.end()) {
                    return false;
                }
                const auto verdict = MorphTargets::Evaluate(
                    a_catalog.morphIndex, hostPaths, morphs->second);
                if (verdict.verdict != MorphTargets::Verdict::kDropped) {
                    return false;
                }
                out.notes.push_back(std::format(
                    "slider {} dropped: moves nothing on the chosen head parts ({})",
                    a_morph.slider, verdict.detail));
                return true;
            });
        }

        return out;
    }
}

namespace Likeness::Resolver
{
    Jslot::WriterChoices ToWriterChoices(const ResolvedFace& a_face)
    {
        Jslot::WriterChoices choices;
        choices.version = Jslot::ObservedVersionBlock();
        choices.weight  = a_face.weight;

        for (const auto& part : a_face.headParts) {
            choices.headPartIdentifiers.push_back(part.formIdentifier);
        }
        choices.hairColor = a_face.hairColorRGB;
        // headTexture absent = skee64's preset load assigns nothing and the
        // character keeps the complexion it has (PresetInterface.cpp
        // ApplyPresetData, D109); absence is attested by real files
        // (Riley.jslot - the .jslot format notes 2.1). Set when an age word or
        // freckles chose one (D109) or Core/KeepCurrent kept the character's.
        choices.headTextureIdentifier = a_face.headTextureIdentifier;

        choices.vanillaMorphs.assign(a_face.morphs.begin(), a_face.morphs.end());
        choices.facePresets.assign(a_face.presets.begin(), a_face.presets.end());

        for (const auto& morph : a_face.customMorphs) {
            choices.customMorphs.push_back({ morph.slider, morph.value });
        }

        for (const auto& tint : a_face.tints) {
            Jslot::TintLayer layer;
            layer.color   = tint.colorARGB;
            layer.index   = tint.index;
            layer.texture = tint.texture;
            choices.tints.push_back(std::move(layer));
        }
        return choices;
    }

    std::vector<std::string> RaceValidityWarnings(
        const ResolvedFace&          a_face,
        const CatalogModel::Catalog& a_catalog)
    {
        std::vector<std::string> warnings;
        for (const auto& part : a_face.headParts) {
            const auto* entry = a_catalog.FindHeadPart(part.formIdentifier);
            if (!entry || entry->validRaceIds.empty()) {
                continue;  // no RNAM data - unrestricted or unknown (V016)
            }
            const bool listed = std::find(entry->validRaceIds.begin(),
                                    entry->validRaceIds.end(),
                                    a_face.raceIdentifier) != entry->validRaceIds.end();
            if (!listed) {
                warnings.push_back(std::format(
                    "{} ({}) does not list race {} in its RNAM valid-races",
                    part.formIdentifier, part.editorID, a_face.raceEditorID));
            }
        }
        return warnings;
    }
}
