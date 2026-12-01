// Offline unit tests for the "random preset" deliverable: Core/RandomSpec
// plus the Resolver.h accessor functions it depends on
// (KnownDescriptorNames/KnownNamedColorNames/KnownSkinToneNames).
//
// The central guarantee under test: every spec RandomSpec::Generate can
// possibly produce, for any seed, resolves cleanly through the REAL
// resolver - the mandatory slots (hair/eyes/brows) always end up with a
// head part (keyword-match or race-default), nothing crashes, and nothing
// outside the pools Resolver.h exposes ever appears in the spec.

#include "Core/AttrSpec.h"
#include "Core/CatalogModel.h"
#include "Core/RandomSpec.h"
#include "Core/Resolver.h"

#include <algorithm>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

using Likeness::AttrSpec::Spec;
using Likeness::CatalogModel::Catalog;
using Likeness::CatalogModel::HeadPartEntry;
using Likeness::CatalogModel::PartType;
using Likeness::CatalogModel::RaceEntry;
using Likeness::Resolver::Resolve;
using Likeness::Resolver::ResolvedFace;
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

    const Likeness::Resolver::ResolvedPart* PartInSlot(
        const ResolvedFace& a_face, const std::string& a_slot)
    {
        const auto it = std::find_if(a_face.headParts.begin(), a_face.headParts.end(),
            [&](const auto& a_part) { return a_part.slot == a_slot; });
        return it != a_face.headParts.end() ? &*it : nullptr;
    }

    // A playable race with both male and female content in every slot the
    // random generator can touch (hair/eyes/brows/scar/facial_hair), plus a
    // second, non-playable race that must never be picked.
    Catalog RichCatalog()
    {
        Catalog out;

        const auto part = [](const char* a_id, const char* a_edid, PartType a_type,
                              bool a_female, bool a_male) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.female         = a_female;
            entry.male           = a_male;
            return entry;
        };

        out.headParts = {
            part("Test.esm|000101", "FemaleHeadTest", PartType::kFace, true, false),
            part("Test.esm|000102", "FemaleMouthTest", PartType::kMisc, true, false),
            part("Test.esm|000111", "MaleHeadTest", PartType::kFace, false, true),
            part("Test.esm|000112", "MaleMouthTest", PartType::kMisc, false, true),

            part("Test.esm|000201", "HairFemaleLongWavy", PartType::kHair, true, false),
            part("Test.esm|000202", "HairFemaleShortBob", PartType::kHair, true, false),
            part("Test.esm|000211", "HairMaleShortCrop", PartType::kHair, false, true),
            part("Test.esm|000212", "HairMaleLongBraid", PartType::kHair, false, true),

            part("Test.esm|000301", "FemaleEyesBlue", PartType::kEyes, true, false),
            part("Test.esm|000302", "FemaleEyesGreen", PartType::kEyes, true, false),
            part("Test.esm|000311", "MaleEyesBrown", PartType::kEyes, false, true),
            part("Test.esm|000312", "MaleEyesHazel", PartType::kEyes, false, true),

            part("Test.esm|000401", "FemaleBrowsThin", PartType::kEyebrows, true, false),
            part("Test.esm|000402", "FemaleBrowsThick", PartType::kEyebrows, true, false),
            part("Test.esm|000411", "MaleBrowsThin", PartType::kEyebrows, false, true),
            part("Test.esm|000412", "MaleBrowsThick", PartType::kEyebrows, false, true),

            part("Test.esm|000501", "FemaleScarCheek01", PartType::kScar, true, false),
            part("Test.esm|000511", "MaleScarCheek01", PartType::kScar, false, true),

            part("Test.esm|000601", "MaleBeardFull", PartType::kFacialHair, false, true),
            part("Test.esm|000602", "MaleBeardStubble", PartType::kFacialHair, false, true),
            // D042 fixture: a small "mod pack" sharing a common prefix
            // ("00KLH_"), mirroring the real modlist finding - every sibling
            // ties on that shared token, so ONLY the numeric suffix
            // distinguishes between them.
            part("Test.esm|000611", "00KLH_Beard01", PartType::kFacialHair, false, true),
            part("Test.esm|000612", "00KLH_Beard02", PartType::kFacialHair, false, true),
            part("Test.esm|000613", "00KLH_Beard03", PartType::kFacialHair, false, true),
        };

        out.colors = {
            { "Test.esm|000701", "Black", 0x101212, true },
            { "Test.esm|000702", "Dark Red", 0x431313, true },
            { "Test.esm|000703", "Bright Blond", 0x514D39, true },
        };

        RaceEntry race;
        race.formIdentifier = "Test.esm|000001";
        race.editorID       = "TestRace";
        race.name           = "Test";
        race.playable       = true;

        race.female.defaultHeadPartIds = {
            "Test.esm|000101", "Test.esm|000102",
            "Test.esm|000301", "Test.esm|000201", "Test.esm|000401",
        };
        race.female.hairColorIds = {
            "Test.esm|000701", "Test.esm|000702", "Test.esm|000703"
        };
        race.female.tints = {
            { 24, "SkinTone", "Tint/SkinTone.dds", 0xDDDDDD },
            { 26, "EyeSocketUpper", "Tint/UpperSocket.dds", 0x000000 },
            { 27, "EyeSocketLower", "Tint/LowerSocket.dds", 0x000000 },
            { 31, "LipColor", "Tint/Lips.dds", 0x774444 },
            { 32, "CheekColor", "Tint/Cheeks.dds", 0x774444 },
            { 36, "Eyeliner", "Tint/Eyeliner.dds", 0x000000 },
            { 54, "Dirt", "Tint/Dirt_01.dds", 0x403020 },
        };

        race.male.defaultHeadPartIds = {
            "Test.esm|000111", "Test.esm|000112",
            "Test.esm|000311", "Test.esm|000211", "Test.esm|000411",
        };
        race.male.hairColorIds = {
            "Test.esm|000701", "Test.esm|000702", "Test.esm|000703"
        };
        race.male.tints = {
            { 24, "SkinTone", "Tint/SkinTone.dds", 0xCCCCCC },
            { 54, "Dirt", "Tint/Dirt_01.dds", 0x403020 },
        };
        out.races.push_back(std::move(race));

        RaceEntry monster;
        monster.formIdentifier = "Test.esm|000002";
        monster.editorID       = "MonsterRace";
        monster.playable       = false;
        out.races.push_back(std::move(monster));

        return out;
    }
}

int main()
{
    using namespace Likeness;

    // The descriptor tables are data (Core/Packs.h): load the core pack the way
    // the runtime would, from the repository copy (tests run from plugin-skse/).
    Packs::SetRuntimeOverride(Packs::LoadFromPath("../data/packs/core.json"));
    if (!Packs::RuntimePacks().Loaded()) {
        std::cout << "FAIL: ../data/packs/core.json did not load\n";
        return 1;
    }

    const auto catalog = RichCatalog();

    // ---------------------------------------------------- [1] determinism
    std::cout << "[1] same seed -> byte-identical spec\n";
    {
        const auto first  = RandomSpec::Generate(catalog, 424242ULL);
        const auto second = RandomSpec::Generate(catalog, 424242ULL);
        Check(first.spec.dump() == second.spec.dump(),
            "two calls with the same seed produce identical JSON");
    }

    std::cout << "[2] different seeds -> spec varies across a run\n";
    {
        std::set<std::string> distinctDumps;
        for (std::uint64_t seed = 0; seed < 50; ++seed) {
            distinctDumps.insert(RandomSpec::Generate(catalog, seed).spec.dump());
        }
        Check(distinctDumps.size() > 1, "50 different seeds do not all collapse to one spec");
    }

    // ------------------------------------------------- [3] statistical sweep
    std::cout << "[3] statistical sweep (300 seeds): pools, bounds, invariants\n";
    {
        const auto descriptorNames = Resolver::KnownDescriptorNames();
        const auto namedColors     = Resolver::KnownNamedColorNames();
        const auto skinTones       = Resolver::KnownSkinToneNames();

        bool sawFemale = false;
        bool sawMale   = false;
        bool everyRaceIsTestRace       = true;
        bool neverWritesWeight         = true;
        bool alwaysBaseNew             = true;
        bool everyDescriptorKnown      = true;
        bool everyDescriptorInRange    = true;
        bool everyHairColorKnown       = true;
        bool everySkinToneKnown        = true;
        bool everySpecParses           = true;
        bool femaleNeverRequestsBeard  = true;
        bool sawFacialHairForMale      = false;
        bool sawScarRequested          = false;
        bool maleNeverGetsMakeup       = true;
        bool sawMakeupForFemale        = false;
        bool sawMarksForMale           = false;

        constexpr int kSeeds = 300;
        for (int seed = 1000; seed < 1000 + kSeeds; ++seed) {
            const auto result = RandomSpec::Generate(catalog, static_cast<std::uint64_t>(seed));
            const Json& spec  = result.spec;

            try {
                (void)Spec::Parse(spec);
            } catch (const std::exception&) {
                everySpecParses = false;
            }

            const std::string sex = spec.value("identity", Json::object()).value("sex", "");
            if (sex == "female") { sawFemale = true; }
            if (sex == "male") { sawMale = true; }

            if (spec.contains("identity") && spec["identity"].contains("race")) {
                if (spec["identity"]["race"].get<std::string>() != "TestRace") {
                    everyRaceIsTestRace = false;
                }
            }

            // D095: weight changes only with a weight word - Random has none.
            if (spec.value("identity", Json::object()).contains("weight")) {
                neverWritesWeight = false;
            }
            if (spec.value("base", "") != "new") {
                alwaysBaseNew = false;
            }

            if (spec.contains("shape") && spec["shape"].contains("descriptors")) {
                for (const auto& [name, value] : spec["shape"]["descriptors"].items()) {
                    if (std::find(descriptorNames.begin(), descriptorNames.end(), name) ==
                        descriptorNames.end()) {
                        everyDescriptorKnown = false;
                    }
                    const double v = value.get<double>();
                    if (v < -1.0 || v > 1.0) {
                        everyDescriptorInRange = false;
                    }
                }
            }

            if (spec.contains("colors")) {
                if (spec["colors"].contains("hair")) {
                    const auto hairColor = spec["colors"]["hair"].get<std::string>();
                    if (std::find(namedColors.begin(), namedColors.end(), hairColor) ==
                        namedColors.end()) {
                        everyHairColorKnown = false;
                    }
                }
                if (spec["colors"].contains("skin")) {
                    const auto skinTone = spec["colors"]["skin"].get<std::string>();
                    if (std::find(skinTones.begin(), skinTones.end(), skinTone) ==
                        skinTones.end()) {
                        everySkinToneKnown = false;
                    }
                }
            }

            if (spec.contains("parts")) {
                if (sex == "female" && spec["parts"].contains("facial_hair")) {
                    femaleNeverRequestsBeard = false;
                }
                if (sex == "male" && spec["parts"].contains("facial_hair")) {
                    sawFacialHairForMale = true;
                }
                if (spec["parts"].contains("scar")) {
                    sawScarRequested = true;
                }
            }

            if (sex == "male" && spec.contains("makeup")) {
                maleNeverGetsMakeup = false;
            }
            if (sex == "female" && spec.contains("makeup")) {
                sawMakeupForFemale = true;
            }
            if (sex == "male" && spec.contains("marks")) {
                sawMarksForMale = true;
            }
        }

        Check(sawFemale && sawMale, "both sexes appear across 300 seeds");
        Check(everyRaceIsTestRace, "the only playable race (TestRace) is always chosen, never MonsterRace");
        Check(neverWritesWeight, "identity.weight never written (the character's weight stays)");
        Check(alwaysBaseNew, "every random spec says base new (a new face, not the character's)");
        Check(everyDescriptorKnown, "every shape descriptor name is one Resolver.h exposes");
        Check(everyDescriptorInRange, "every shape descriptor value within -1..1");
        Check(everyHairColorKnown, "every colors.hair value is one Resolver.h exposes");
        Check(everySkinToneKnown, "every colors.skin value is one Resolver.h exposes");
        Check(everySpecParses, "every generated spec parses via AttrSpec::Spec::Parse");
        Check(femaleNeverRequestsBeard, "parts.facial_hair is never requested when sex=female");
        Check(sawFacialHairForMale, "parts.facial_hair IS requested at least once when sex=male");
        Check(sawScarRequested, "parts.scar is requested at least once across 300 seeds");
        Check(maleNeverGetsMakeup,
            "D043: spec.makeup is never present when sex=male (lips/cheeks/eyeliner/"
            "eyesocket_upper/eyesocket_lower are female-only)");
        Check(sawMakeupForFemale, "D043: spec.makeup IS present at least once when sex=female");
        Check(sawMarksForMale,
            "D043: spec.marks (dirt/freckles) still appears for sex=male - only makeup is restricted");
    }

    // ---------------------------------- [4] integration with the real resolver
    std::cout << "[4] generated specs resolve cleanly through the real resolver\n";
    {
        bool mandatorySlotsAlwaysFilled = true;
        bool neverThrew                 = true;
        bool femaleNeverGetsFacialHair  = true;

        for (int seed = 0; seed < 200; ++seed) {
            const auto result = RandomSpec::Generate(catalog, static_cast<std::uint64_t>(seed));
            try {
                const auto spec = Spec::Parse(result.spec);
                const auto face = Resolve(spec, catalog);

                if (!PartInSlot(face, "hair") || !PartInSlot(face, "eyes") ||
                    !PartInSlot(face, "brows")) {
                    mandatorySlotsAlwaysFilled = false;
                }
                if (!face.female && spec.sex && *spec.sex != "male") {
                    // sanity: our own sex flag should match what we asked for
                }
                if (face.female && PartInSlot(face, "facial_hair")) {
                    femaleNeverGetsFacialHair = false;
                }
            } catch (const std::exception&) {
                neverThrew = false;
            }
        }

        Check(neverThrew, "no generated spec ever throws through Parse+Resolve");
        Check(mandatorySlotsAlwaysFilled,
            "hair/eyes/brows always resolve (keyword-match or race-default) for every seed");
        Check(femaleNeverGetsFacialHair, "a resolved female face never carries a facial_hair part");
    }

    // ----------------------------------- [5] identity locked to the actor (D039)
    std::cout << "[5] Constraints.forceFemale/forceRaceFormIdentifier are never overridden\n";
    {
        RandomSpec::Constraints lockMale;
        lockMale.forceFemale             = false;
        lockMale.forceRaceFormIdentifier = "Test.esm|000001";

        RandomSpec::Constraints lockFemale;
        lockFemale.forceFemale             = true;
        lockFemale.forceRaceFormIdentifier = "Test.esm|000001";

        bool maleLockHeld     = true;
        bool femaleLockHeld   = true;
        bool maleNeverBeardless = false;  // sanity: male lock still lets facial_hair vary
        for (int seed = 0; seed < 200; ++seed) {
            const auto asMale =
                RandomSpec::Generate(catalog, static_cast<std::uint64_t>(seed), lockMale);
            if (asMale.spec["identity"]["sex"] != "male" ||
                asMale.spec["identity"]["race"] != "TestRace") {
                maleLockHeld = false;
            }
            if (asMale.spec.contains("parts") && asMale.spec["parts"].contains("facial_hair")) {
                maleNeverBeardless = true;
            }

            const auto asFemale =
                RandomSpec::Generate(catalog, static_cast<std::uint64_t>(seed), lockFemale);
            if (asFemale.spec["identity"]["sex"] != "female" ||
                asFemale.spec["identity"]["race"] != "TestRace") {
                femaleLockHeld = false;
            }
            if (asFemale.spec.contains("parts") && asFemale.spec["parts"].contains("facial_hair")) {
                femaleLockHeld = false;  // must NEVER happen for a locked-female spec
            }
        }
        Check(maleLockHeld, "forceFemale=false + forceRaceFormIdentifier=TestRace holds for 200 seeds");
        Check(femaleLockHeld,
            "forceFemale=true + forceRaceFormIdentifier=TestRace holds for 200 seeds "
            "(and facial_hair is never requested)");
        Check(maleNeverBeardless,
            "locking identity does not also freeze parts - facial_hair still varies for the male lock");

        // A race identifier the catalog does not know (should never happen for a
        // real player character, but the module must degrade gracefully, not crash
        // or silently mislabel the fallback as "locked").
        RandomSpec::Constraints unknownRace;
        unknownRace.forceRaceFormIdentifier = "Bogus.esm|999999";
        const auto fallback = RandomSpec::Generate(catalog, 777ULL, unknownRace);
        Check(fallback.spec["identity"]["race"] == "TestRace",
            "an unrecognized forceRaceFormIdentifier still resolves to the only playable race, not a crash");
        const bool sawFallbackNote = std::any_of(fallback.notes.begin(), fallback.notes.end(),
            [](const std::string& a_note) {
                return a_note.find("not in the catalog's playable list") != std::string::npos;
            });
        Check(sawFallbackNote, "an unrecognized forceRaceFormIdentifier is explained in notes, not silent");
    }

    // --------------- [6] D040: a drawn keyword always matches a REAL part of
    // the locked sex - never a silent fallback to the race default. This is
    // the regression test for the actual bug: sampling from a sex-agnostic
    // word list meant a locked-male draw could pick a word that matched zero
    // male parts (measured on a real modlist: ~74% of hair tokens), so the
    // resolver quietly fell back to the same race-default hair almost every
    // time - "Random" looked broken (same face 4 times out of 5) even though
    // nothing crashed and nothing was technically wrong per-spec. The fix
    // samples a real part from the sex-filtered pool FIRST, so this must now
    // hold unconditionally.
    std::cout << "[6] D040: a requested part slot ALWAYS resolves via "
                 "keyword-match for the locked sex, never race-default\n";
    {
        RandomSpec::Constraints lockMale;
        lockMale.forceFemale             = false;
        lockMale.forceRaceFormIdentifier = "Test.esm|000001";
        RandomSpec::Constraints lockFemale;
        lockFemale.forceFemale             = true;
        lockFemale.forceRaceFormIdentifier = "Test.esm|000001";

        bool alwaysKeywordMatch = true;
        int  slotsChecked       = 0;
        for (const auto& constraints : { lockMale, lockFemale }) {
            for (int seed = 0; seed < 300; ++seed) {
                const auto result =
                    RandomSpec::Generate(catalog, static_cast<std::uint64_t>(seed), constraints);
                const auto spec = Spec::Parse(result.spec);
                const auto face = Resolve(spec, catalog);
                if (!result.spec.contains("parts")) {
                    continue;
                }
                for (const auto& [slot, ignored] : result.spec["parts"].items()) {
                    const auto* resolved = PartInSlot(face, slot);
                    ++slotsChecked;
                    if (!resolved || resolved->source != "keyword-match") {
                        alwaysKeywordMatch = false;
                    }
                }
            }
        }
        Check(slotsChecked > 0, "the sweep above actually exercised at least one requested part slot");
        Check(alwaysKeywordMatch,
            "every slot RandomSpec requested resolved via keyword-match (never race-default) "
            "across 600 locked-sex generations");
    }

    // --------------- [7] D042: a shared mod-pack prefix does not collapse
    // variety onto one part. The fixture's three "00KLH_Beard0N" parts all
    // share the tokens "00"/"klh" - only the trailing digit distinguishes
    // them. Before D042, picking a uniformly random token per part meant
    // "00"/"klh" (common to all three, PLUS present on every draw that
    // happens to land on one of these three) tied them together, and the
    // resolver's lowest-formIdentifier tie-break always won the same one -
    // measured on the real modlist at 16.3% of 2000 draws landing on a
    // single result, top 4 results = 46% of all draws ("always the same
    // beard", the reported symptom). D042 prefers the RAREST token per part
    // (here, the part's own digit suffix), which is unique per part in this
    // fixture - so every seed that lands on one of the three should resolve
    // to THAT exact one, not always the same sibling.
    std::cout << "[7] D042: a shared mod-pack prefix (00KLH_Beard01/02/03) "
                 "does not collapse onto one result\n";
    {
        RandomSpec::Constraints lockMale;
        lockMale.forceFemale             = false;
        lockMale.forceRaceFormIdentifier = "Test.esm|000001";

        std::map<std::string, int> resultCounts;  // formIdentifier -> hits
        int                        totalFacialHairHits = 0;
        for (int seed = 0; seed < 1000; ++seed) {
            const auto result =
                RandomSpec::Generate(catalog, static_cast<std::uint64_t>(seed), lockMale);
            const auto spec = Spec::Parse(result.spec);
            const auto face = Resolve(spec, catalog);
            const auto* resolved = PartInSlot(face, "facial_hair");
            if (resolved) {
                ++resultCounts[resolved->formIdentifier];
                ++totalFacialHairHits;
            }
        }

        Check(totalFacialHairHits > 50,
            "the sweep produced a meaningful sample of facial_hair resolutions");

        int maxHits = 0;
        for (const auto& [formId, count] : resultCounts) {
            maxHits = std::max(maxHits, count);
        }
        const double topShare =
            totalFacialHairHits > 0
                ? static_cast<double>(maxHits) / static_cast<double>(totalFacialHairHits)
                : 1.0;
        Check(topShare < 0.6,
            "no single facial_hair result dominates more than 60% of resolutions "
            "(pre-D042 measurement on the real modlist: top result at 16.3%, "
            "top 4 combined at 46%)");

        const bool sawAtLeastTwoKlhSiblings =
            (resultCounts.count("Test.esm|000611") ? 1 : 0) +
                (resultCounts.count("Test.esm|000612") ? 1 : 0) +
                (resultCounts.count("Test.esm|000613") ? 1 : 0) >=
            2;
        Check(sawAtLeastTwoKlhSiblings,
            "at least two of the three same-prefix siblings actually appear across 1000 seeds "
            "(not just one winning every tie)");
    }

    std::cout << "\n" << (g_failures == 0 ? "ALL PASS" : "FAILURES") << " ("
              << (g_checks - g_failures) << "/" << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}
