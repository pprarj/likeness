#include "RandomSpec.h"

#include "ParserVocab.h"
#include "Resolver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <random>

namespace Likeness::RandomSpec
{
    namespace
    {
        double RandRange(std::mt19937_64& a_rng, double a_lo, double a_hi)
        {
            std::uniform_real_distribution<double> dist(a_lo, a_hi);
            return dist(a_rng);
        }

        bool Chance(std::mt19937_64& a_rng, double a_probability)
        {
            std::uniform_real_distribution<double> dist(0.0, 1.0);
            return dist(a_rng) < a_probability;
        }

        const std::string& PickUniform(std::mt19937_64& a_rng,
                                        const std::vector<std::string>& a_pool)
        {
            std::uniform_int_distribution<std::size_t> dist(0, a_pool.size() - 1);
            return a_pool[dist(a_rng)];
        }

        CatalogModel::PartType PartTypeForSlot(const std::string& a_slot)
        {
            using CatalogModel::PartType;
            if (a_slot == "hair") { return PartType::kHair; }
            if (a_slot == "eyes") { return PartType::kEyes; }
            if (a_slot == "brows") { return PartType::kEyebrows; }
            if (a_slot == "scar") { return PartType::kScar; }
            if (a_slot == "facial_hair") { return PartType::kFacialHair; }
            return PartType::kUnknown;
        }

        // Requests a single random keyword for a part slot with the given
        // probability. Omitting the slot entirely is always a valid, always-
        // resolvable choice (the resolver falls back to the race default for
        // the mandatory slots - hair/eyes/brows - the attribute spec 2.4),
        // so an empty pool or a losing coin flip is never a failure case
        // here, just "let the resolver decide".
        //
        // Samples a REAL installed head part from the catalog, already
        // filtered by type AND the locked sex, then derives the keyword from
        // THAT part's own name (D040). Earlier this drew a
        // keyword from ParserVocab's per-slot vocabulary, which mixes BOTH
        // sexes' part names together - on a real modlist (measured: 3324
        // playable hair parts, 1063 male vs 2256 female) up to ~74% of hair
        // tokens matched ZERO male part, so a locked-male draw silently
        // missed most of the time and the resolver fell back to the same
        // race-default hair over and over. Sampling the part first and
        // reading the keyword off of it guarantees at least one real match
        // of the correct sex every time the coin flip succeeds.
        //
        // D042: the token READ OFF the chosen part must also be a
        // DISTINGUISHING one, not just any of its tokens. A word shared by a
        // whole mod pack (e.g. every beard in one pack starting with the
        // same "00KLH_" prefix) ties every sibling at the same
        // KeywordScore, and the resolver's tie-break (lowest formIdentifier)
        // then always resolves to the SAME one part - regardless of which
        // part was actually sampled here. Measured on a real modlist (153
        // male facial_hair parts): picking a uniformly random token per part
        // collapsed 2000 draws onto the single most common result 16.3% of
        // the time (top 4 results = 46% of all draws - "always the same
        // beard"); preferring the RAREST token per part (ties broken
        // randomly) spreads the same 2000 draws so the top result appears
        // only 3.2% of the time. Frequency is counted across this SAME
        // sex+type-filtered pool - the pool the resolver itself searches -
        // not the whole catalog, so "rare" means "rare where it matters".
        void MaybeAddPart(Json& a_parts, std::vector<std::string>& a_notes,
                          std::mt19937_64& a_rng, const CatalogModel::Catalog& a_catalog,
                          const std::string& a_slot, bool a_female,
                          double a_probability)
        {
            if (!Chance(a_rng, a_probability)) {
                return;
            }
            const auto type = PartTypeForSlot(a_slot);
            std::vector<const CatalogModel::HeadPartEntry*> pool;
            for (const auto& part : a_catalog.headParts) {
                if (!part.playable || part.extraPart || part.type != type) {
                    continue;
                }
                if (a_female ? !part.female : !part.male) {
                    continue;
                }
                pool.push_back(&part);
            }
            if (pool.empty()) {
                return;
            }

            const auto tokensOf = [](const CatalogModel::HeadPartEntry* a_part) {
                std::vector<std::string> tokens;
                for (const auto& src : { a_part->editorID, a_part->name }) {
                    for (const auto& token : ParserVocab::Tokenize(src)) {
                        if (!ParserVocab::IsStopToken(token)) {
                            tokens.push_back(token);
                        }
                    }
                }
                return tokens;
            };

            // Token frequency across the WHOLE filtered pool (how many parts
            // of this slot+sex a given word appears in) - the same pool the
            // resolver's KeywordScore will search, so this is exactly the
            // ambiguity the resolver would face with each candidate word.
            std::map<std::string, int> frequency;
            std::vector<std::vector<std::string>> tokensByPart(pool.size());
            for (std::size_t i = 0; i < pool.size(); ++i) {
                tokensByPart[i] = tokensOf(pool[i]);
                for (const auto& token : tokensByPart[i]) {
                    ++frequency[token];
                }
            }

            std::uniform_int_distribution<std::size_t> partDist(0, pool.size() - 1);
            const auto chosenIndex = partDist(a_rng);
            const auto& tokens      = tokensByPart[chosenIndex];
            if (tokens.empty()) {
                return;
            }

            // Not std::min: it collides with the Windows.h macro pulled in
            // by the main plugin target's PCH (documented project trap -
            // the session notes "armadilhas conhecidas").
            int rarest = frequency.at(tokens.front());
            for (const auto& token : tokens) {
                const int count = frequency.at(token);
                if (count < rarest) {
                    rarest = count;
                }
            }
            std::vector<std::string> distinguishing;
            for (const auto& token : tokens) {
                if (frequency.at(token) == rarest) {
                    distinguishing.push_back(token);
                }
            }
            const auto& keyword = PickUniform(a_rng, distinguishing);
            a_parts[a_slot]["keywords"] = Json::array({ keyword });
            a_notes.push_back(std::format("random: parts.{} keyword '{}'", a_slot, keyword));
        }

        struct TintPick
        {
            const char* section;   // "makeup" | "marks"
            const char* category;
            double      probability;
            bool        withColor;
        };
        // Probabilities and intensity range are design content (same
        // standing as the color/skin-tone tables in Resolver.cpp) - kept
        // moderate on purpose so a random preset reads as "a face with a
        // few deliberate touches", not everything maxed out at once.
        // Tunable after real in-game rounds, same class as V015/D009.7.
        constexpr std::array<TintPick, 7> kTintPicks = { {
            { "makeup", "lips", 0.35, true },
            { "makeup", "cheeks", 0.30, true },
            { "makeup", "eyeliner", 0.30, true },
            { "makeup", "eyesocket_upper", 0.20, true },
            { "makeup", "eyesocket_lower", 0.20, true },
            { "marks", "dirt", 0.15, false },
            { "marks", "freckles", 0.25, false },
        } };
    }

    Result Generate(const CatalogModel::Catalog&    a_catalog,
                     std::uint64_t                   a_seed,
                     const Constraints&               a_constraints)
    {
        std::mt19937_64 rng(a_seed);
        Result result;
        Json&  spec = result.spec;
        spec["spec"] = 1;
        // A new face, not the character's: what the spec leaves out comes
        // from the race defaults (Core/KeepCurrent). The weight is still the
        // character's - Random never writes identity.weight (D095).
        spec["base"] = "new";

        // ---------------------------------------------------------- identity
        std::vector<const CatalogModel::RaceEntry*> playableRaces;
        for (const auto& race : a_catalog.races) {
            if (race.playable) {
                playableRaces.push_back(&race);
            }
        }

        const CatalogModel::RaceEntry* race = nullptr;
        bool                            raceLocked = false;
        if (a_constraints.forceRaceFormIdentifier) {
            const auto it = std::find_if(playableRaces.begin(), playableRaces.end(),
                [&](const CatalogModel::RaceEntry* a_entry) {
                    return a_entry->formIdentifier == *a_constraints.forceRaceFormIdentifier;
                });
            if (it != playableRaces.end()) {
                race       = *it;
                raceLocked = true;
            } else {
                result.notes.push_back(
                    "random: your character's race is not in the catalog's playable "
                    "list - picking a random race instead (this should not happen "
                    "for a normal player character)");
            }
        }
        if (!race && !playableRaces.empty()) {
            std::uniform_int_distribution<std::size_t> dist(0, playableRaces.size() - 1);
            race = playableRaces[dist(rng)];
        }

        bool female;
        bool sexLocked = false;
        if (a_constraints.forceFemale) {
            female    = *a_constraints.forceFemale;
            sexLocked = true;
        } else {
            female = Chance(rng, 0.5);
        }

        Json identity = Json::object();
        if (race) {
            const std::string& label = race->editorID.empty() ? race->name : race->editorID;
            identity["race"] = label;
            result.notes.push_back(raceLocked
                ? std::format("random: identity.race '{}' (kept - your character's actual race)",
                      label)
                : std::format("random: identity.race '{}'", label));
        } else {
            result.notes.push_back(
                "random: no playable race in the catalog, resolver default applies");
        }
        identity["sex"]  = female ? "female" : "male";
        spec["identity"] = identity;
        result.notes.push_back(sexLocked
            ? std::format("random: identity.sex '{}' (kept - your character's actual sex), "
                           "weight kept from your character",
                  female ? "female" : "male")
            : std::format("random: identity.sex '{}', weight kept from your character",
                  female ? "female" : "male"));

        // -------------------------------------------------------------- shape
        Json descriptors = Json::object();
        for (const auto& name : Resolver::KnownDescriptorNames()) {
            if (Chance(rng, 0.5)) {
                descriptors[name] = std::round(RandRange(rng, -0.7, 0.7) * 100.0) / 100.0;
            }
        }
        if (!descriptors.empty()) {
            spec["shape"]["descriptors"] = descriptors;
            result.notes.push_back(std::format(
                "random: {} shape descriptor(s) touched", descriptors.size()));
        }

        // -------------------------------------------------------------- parts
        Json parts = Json::object();
        MaybeAddPart(parts, result.notes, rng, a_catalog, "hair", female, 0.85);
        MaybeAddPart(parts, result.notes, rng, a_catalog, "eyes", female, 0.85);
        MaybeAddPart(parts, result.notes, rng, a_catalog, "brows", female, 0.85);
        MaybeAddPart(parts, result.notes, rng, a_catalog, "scar", female, 0.25);
        if (!female) {
            // Resolver marks facial_hair unresolved for sex=female (not
            // applicable) - never even roll for it in that case, same as a
            // player who already knows the rule would not bother typing it.
            MaybeAddPart(parts, result.notes, rng, a_catalog, "facial_hair", female, 0.4);
        }
        if (!parts.empty()) {
            spec["parts"] = parts;
        }

        // ------------------------------------------------------------- colors
        const auto namedColors = Resolver::KnownNamedColorNames();
        const auto skinTones   = Resolver::KnownSkinToneNames();
        Json       colors      = Json::object();
        if (!namedColors.empty()) {
            const auto& hairColor = PickUniform(rng, namedColors);
            colors["hair"] = hairColor;
            result.notes.push_back(std::format("random: colors.hair '{}'", hairColor));
        }
        if (!skinTones.empty()) {
            const auto& skinTone = PickUniform(rng, skinTones);
            colors["skin"] = skinTone;
            result.notes.push_back(std::format("random: colors.skin '{}'", skinTone));
        }
        if (!colors.empty()) {
            spec["colors"] = colors;
        }

        // ------------------------------------------------------- makeup/marks
        Json makeup = Json::object();
        Json marks  = Json::object();
        for (const auto& pick : kTintPicks) {
            // D043 (author feedback, real in-game test): makeup categories
            // (lips/cheeks/eyeliner/eyesocket_upper/eyesocket_lower) are
            // never rolled for a male character - same design choice as
            // facial_hair being male-only (D038), just the mirror case.
            // marks (dirt/freckles) are gender-neutral and stay available
            // for both - they are not makeup.
            if (!female && std::string(pick.section) == "makeup") {
                continue;
            }
            if (!Chance(rng, pick.probability)) {
                continue;
            }
            const double intensity = std::round(RandRange(rng, 0.2, 0.7) * 100.0) / 100.0;
            Json         entry     = Json::object();
            entry["intensity"]     = intensity;
            std::string colorNote;
            if (pick.withColor && !namedColors.empty()) {
                const auto& color = PickUniform(rng, namedColors);
                entry["color"]    = color;
                colorNote         = std::format(" color '{}'", color);
            }
            const bool isMark = std::string(pick.section) == "marks";
            (isMark ? marks : makeup)[pick.category] = entry;
            result.notes.push_back(std::format("random: {}.{}{} intensity {:.2f}",
                pick.section, pick.category, colorNote, intensity));
        }
        if (!makeup.empty()) {
            spec["makeup"] = makeup;
        }
        if (!marks.empty()) {
            spec["marks"] = marks;
        }

        return result;
    }
}
