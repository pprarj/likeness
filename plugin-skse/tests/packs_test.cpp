// Offline unit tests for K5: descriptor packs as data (Core/Packs), the
// ecosystem packs shipped under data/packs/, conservative token matching of
// slider names, the marks on the resolver output and the ranked candidates.
//
// Run from plugin-skse/ (the data and the fixtures are found relative to it).
// Real-file checks skip with a message when the third-party fixtures are absent.

#include "Core/AttrSpec.h"
#include "Core/CatalogModel.h"
#include "Core/Packs.h"
#include "Core/Resolver.h"
#include "Core/ResultPayload.h"
#include "Core/SliderCatalog.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

using Likeness::AttrSpec::Spec;
using Likeness::CatalogModel::Catalog;
using Likeness::CatalogModel::HeadPartEntry;
using Likeness::CatalogModel::PartType;
using Likeness::CatalogModel::RaceEntry;
using Likeness::Resolver::ResolvedFace;
using Json = nlohmann::json;
namespace Packs = Likeness::Packs;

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

    double Soft(double a_raw, double a_limit)
    {
        return a_limit * std::tanh(a_raw / a_limit);
    }

    bool Near(double a_value, double a_expected)
    {
        return std::fabs(a_value - a_expected) < 1e-9;
    }

    const Likeness::Resolver::ResolvedCustomMorph* CustomOf(
        const ResolvedFace& a_face, const std::string& a_slider)
    {
        const auto it = std::find_if(a_face.customMorphs.begin(), a_face.customMorphs.end(),
            [&](const auto& a_morph) { return a_morph.slider == a_slider; });
        return it != a_face.customMorphs.end() ? &*it : nullptr;
    }

    // One playable race with the given extended sliders for both sexes, a
    // handful of default parts, and (optionally) a part from the High Poly
    // Head plugin so the HPH packs can activate.
    Catalog MakeCatalog(std::vector<std::string> a_sliders, bool a_hph, int a_hairs = 3)
    {
        Catalog out;
        const auto part = [](const std::string& a_id, const std::string& a_edid, PartType a_type) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.female         = true;
            entry.male           = true;
            return entry;
        };
        out.headParts.push_back(part("Test.esm|000101", "HeadTest", PartType::kFace));
        out.headParts.push_back(part("Test.esm|000301", "EyesBlue", PartType::kEyes));
        out.headParts.push_back(part("Test.esm|000401", "BrowsThin", PartType::kEyebrows));
        for (int i = 0; i < a_hairs; ++i) {
            out.headParts.push_back(part(std::format("Test.esm|0002{:02d}", i),
                i % 2 == 0 ? std::format("HairLongWavy{}", i) : std::format("HairLongStraight{}", i),
                PartType::kHair));
        }
        if (a_hph) {
            out.headParts.push_back(part("High Poly Head.esm|000800", "HPHHead", PartType::kFace));
        }
        out.colors = { { "Test.esm|000701", "Black", 0x101212, true } };
        RaceEntry race;
        race.formIdentifier = "Test.esm|000001";
        race.editorID       = "TestRace";
        race.name           = "Test";
        race.playable       = true;
        race.female.defaultHeadPartIds = { "Test.esm|000101", "Test.esm|000301",
            "Test.esm|000200", "Test.esm|000401" };
        race.female.hairColorIds = { "Test.esm|000701" };
        race.female.tints = { { 24, "SkinTone", "Tint/SkinTone.dds", 0xDDDDDD } };
        race.male = race.female;
        std::sort(a_sliders.begin(), a_sliders.end());
        race.female.extendedSliders = a_sliders;
        race.male.extendedSliders   = a_sliders;
        out.races.push_back(std::move(race));
        return out;
    }

    ResolvedFace Run(const Catalog& a_catalog, const char* a_sex, const char* a_descriptors,
        const Packs::PackSet& a_packs)
    {
        const auto spec = Spec::Parse(Json::parse(std::string(R"({"spec":1,"identity":{"race":"test","sex":")") +
                                                   a_sex + R"("},"shape":{"descriptors":)" +
                                                   a_descriptors + "}}"));
        return Likeness::Resolver::Resolve(spec, a_catalog, nullptr, &a_packs);
    }

    bool HasUnresolved(const ResolvedFace& a_face, const std::string& a_attribute)
    {
        return std::any_of(a_face.unresolved.begin(), a_face.unresolved.end(),
            [&](const auto& a_item) { return a_item.attribute == a_attribute; });
    }

    const std::vector<std::string> kHphSliders = {
        "CME_BrowSlope", "CME_MouthHeight", "CME_EyelashLength", "EFM_Brow_Height",
        "EFM_Cheek_Shape", "EFM_Cheek_Height", "EFM_Cheek_Depth", "EFM_Nose_Wing_Thickness",
        "LDD_CVEO_GeneralLashLength", "EFM_Chin_Shape", "AC_BackSpike", "ABGoam_HideEars",
        "CME_NoseLength",
    };

    void TestParsing()
    {
        std::cout << "[1] pack documents: valid, invalid, missing path, shipped set\n";
        Packs::PackSet set;
        const Json good = Json::parse(R"({"version":1,"name":"t","vanilla":[
            {"descriptor":"x_y","axis":3,"weight":0.5}],"extended":[
            {"descriptor":"x_y","slider":"CME_X","scale":0.5,"limit":1.0}],
            "limits":[{"slider":"CME_X","limit":2.0}],"known":["AC_"]})");
        Check(Packs::AddPackJson(set, "good", good) && set.Loaded(), "a valid pack loads");
        Check(!Packs::AddPackJson(set, "dup", good) &&
                  set.loadLog.back().find("already loaded") != std::string::npos,
            "a second pack with the same name is skipped and logged");

        const auto rejects = [&](const char* a_label, const char* a_text, const char* a_why) {
            Packs::PackSet probe;
            const bool added = Packs::AddPackJson(probe, a_label, Json::parse(a_text));
            Check(!added && !probe.loadLog.empty() &&
                      probe.loadLog.back().find(a_why) != std::string::npos &&
                      probe.loadLog.back().find(a_label) != std::string::npos,
                std::string("rejected with the source and the reason: ") + a_label);
        };
        rejects("v2", R"({"version":2,"name":"t"})", "version");
        rejects("noname", R"({"version":1})", "name");
        rejects("axis", R"({"version":1,"name":"t","vanilla":[{"descriptor":"a","axis":18,"weight":1}]})", "axis");
        rejects("limit0", R"({"version":1,"name":"t","extended":[{"descriptor":"a","slider":"S","scale":1,"limit":0}]})", "limit");
        rejects("sex", R"({"version":1,"name":"t","activation":{"sex":"other"}})", "sex");
        rejects("array", R"([1,2])", "object");

        const auto missing = Packs::LoadFromPath("tests/fixtures/no-such-packs-dir");
        Check(!missing.Loaded() && !missing.loadLog.empty() &&
                  missing.loadLog.front().find("no-such-packs-dir") != std::string::npos,
            "a missing path is logged with the path and loads nothing");

        const auto shipped = Packs::LoadFromPath("../data/packs");
        std::vector<std::string> names;
        for (const auto& pack : shipped.packs) {
            names.push_back(pack.name);
        }
        Check(names == std::vector<std::string>{ "core", "hair-length", "known", "cveo", "hph-female",
                           "hph-male" },
            "shipped packs load, ordered by priority then name");
    }

    void TestActivation()
    {
        std::cout << "[2] activation: ecosystem (plugin), sex, slider; known entries\n";
        const auto set = Packs::LoadFromPath("../data/packs");
        const auto names = [&](const Catalog& a_catalog, bool a_female) {
            return Packs::Activate(set, a_catalog,
                a_female ? a_catalog.races[0].female : a_catalog.races[0].male, a_female).packNames;
        };
        const auto hph = MakeCatalog(kHphSliders, true);
        const auto plain = MakeCatalog({ "CME_MouthWidth" }, false);

        Check(names(hph, true) == std::vector<std::string>{ "core", "known", "cveo", "hph-female" },
            "HPH + female: core, known, cveo (slider present), hph-female");
        Check(names(hph, false) == std::vector<std::string>{ "core", "known", "cveo", "hph-male" },
            "HPH + male: hph-male, not hph-female");
        Check(names(plain, true) == std::vector<std::string>{ "core", "known" },
            "no HPH plugin and no CVEO slider: only core and known");

        const auto active = Packs::Activate(set, hph, hph.races[0].female, true);
        Check(active.IsKnown("AC_BackSpike") && active.IsKnown("ABGoam_HideEars") &&
                  active.IsKnown("ACGoam_EarHuman") && active.IsKnown("ahgoam_sshape"),
            "AC_ and the *Goam_ namespaces are known, case-insensitive");
        Check(!active.IsKnown("CME_MouthWidth") && !active.IsKnown("AC") && !active.IsKnown("EFM_Goam"),
            "other names, and names without the namespace underscore, are not");
        Check(active.CoversSlider("EFM_Cheek_Shape") && active.CoversSlider("EFM_Cheek_Height") &&
                  !active.CoversSlider("CME_NoseLength"),
            "covered = a row or a limit row names the slider");
    }

    void TestTokenKeys()
    {
        std::cout << "[3] token keys\n";
        Check(Packs::DescriptorTokenKey("mouth_width") == Packs::SliderTokenKey("CME_MouthWidth"),
            "mouth_width == CME_MouthWidth");
        Check(Packs::DescriptorTokenKey("cheek_width") == Packs::SliderTokenKey("EFM_Cheeks_Width"),
            "plural folds: cheeks -> cheek");
        Check(Packs::SliderTokenKey("DI_Right_Eye_Rotation") ==
                  Packs::SliderTokenKey("DIRightEyeRotation"),
            "the two-letter sorting prefix is dropped with or without underscore");
        Check(Packs::SliderTokenKey("CME_Nose").empty() && Packs::DescriptorTokenKey("nose").empty(),
            "a one-token name has no key");
        Check(Packs::DescriptorTokenKey("brow_height") != Packs::DescriptorTokenKey("brow_arch"),
            "different token sets differ");
    }

    void TestHphRanges()
    {
        std::cout << "[4] HPH packs: female and male values inside the corpus ranges (R3.7)\n";
        const auto set = Packs::LoadFromPath("../data/packs");
        const auto catalog = MakeCatalog(kHphSliders, true);
        const char* descriptors = R"({"brow_height":1.0,"cheekbone_prominence":1.0,"mouth_height":1.0,
            "lash_length":1.0,"nose_width":1.0,"brow_arch":1.0})";

        const auto female = Run(catalog, "female", descriptors, set);
        const auto male   = Run(catalog, "male", descriptors, set);

        const auto* browF = CustomOf(female, "EFM_Brow_Height");
        Check(browF && browF->origin == "pack:hph-female" && !browF->estimated &&
                  std::fabs(browF->value) <= 2.65 + 1e-9 && std::fabs(browF->value) > 0.5,
            "female EFM_Brow_Height: pack value inside p10..p90 magnitude (<= 2.65)");
        const auto* cheekF = CustomOf(female, "EFM_Cheek_Shape");
        Check(cheekF && std::fabs(cheekF->value) <= 1.51 + 1e-9 && cheekF->origin == "pack:hph-female",
            "female EFM_Cheek_Shape: inside 1.50");
        const auto* mouthF = CustomOf(female, "CME_MouthHeight");
        Check(mouthF && std::fabs(mouthF->value) <= 0.7, "female CME_MouthHeight: inside +-0.7");
        const auto* lash = CustomOf(female, "LDD_CVEO_GeneralLashLength");
        Check(lash && lash->value > 0.0 && lash->value <= 0.39 + 1e-9 && lash->origin == "pack:cveo",
            "CVEO lash length: inside 0.07..0.39, origin pack:cveo");
        Check(CustomOf(female, "EFM_Nose_Wing_Thickness") == nullptr,
            "a male-only slider row does not fire for a female");

        const auto* cheekM = CustomOf(male, "EFM_Cheek_Shape");
        Check(cheekM && std::fabs(cheekM->value) <= 2.39 + 1e-9 && cheekM->origin == "pack:hph-male",
            "male EFM_Cheek_Shape: inside 2.39");
        Check(cheekF && cheekM && std::fabs(cheekM->value) > std::fabs(cheekF->value),
            "the same descriptor gives the male its own, larger scale");
        const auto* wingM = CustomOf(male, "EFM_Nose_Wing_Thickness");
        Check(wingM && std::fabs(wingM->value) <= 1.95 + 1e-9, "male EFM_Nose_Wing_Thickness: inside 1.94");
        const auto* browM = CustomOf(male, "EFM_Brow_Height");
        Check(browM && browM->estimated && browM->origin == "token",
            "male EFM_Brow_Height has no male row: the token layer moves it, marked estimated");

        // without the HPH plugin the HPH rows do not exist
        const auto plain = MakeCatalog(kHphSliders, false);
        const auto femalePlain = Run(plain, "female", descriptors, set);
        Check(CustomOf(femalePlain, "EFM_Cheek_Shape") == nullptr,
            "no HPH plugin: the HPH slider row does not fire");
        const auto* browPlain = CustomOf(femalePlain, "EFM_Brow_Height");
        Check(browPlain && browPlain->estimated, "no HPH plugin: the same slider falls to the token layer");

        // limit rows: HPH female and male raise EFM_Cheek_Depth, each its own
        const char* both = R"({"cheekbone_prominence":1.0,"cheek_hollow":-1.0})";
        const auto faceF     = Run(catalog, "female", both, set);
        const auto faceM     = Run(catalog, "male", both, set);
        const auto facePlain = Run(plain, "female", both, set);
        const auto depthF     = CustomOf(faceF, "EFM_Cheek_Depth");
        const auto depthM     = CustomOf(faceM, "EFM_Cheek_Depth");
        const auto depthPlain = CustomOf(facePlain, "EFM_Cheek_Depth");
        if (depthF && depthM && depthPlain) {
            std::cout << "  measured EFM_Cheek_Depth: plain " << depthPlain->value << ", female "
                      << depthF->value << ", male " << depthM->value << "\n";
        }
        Check(depthF && depthM && depthPlain && std::fabs(depthF->value) > std::fabs(depthPlain->value) &&
                  std::fabs(depthM->value) > std::fabs(depthF->value),
            "limit rows: plain < HPH female < HPH male for the same accumulated value");
    }

    void TestTokenLayer()
    {
        std::cout << "[5] token layer: conservative, marked, never over a covered or known slider\n";
        const auto set = Packs::LoadFromPath("../data/packs");
        const auto catalog = MakeCatalog(kHphSliders, true);
        const auto face = Run(catalog, "female", R"({"nose_length":1.0})", set);
        const auto* nose = CustomOf(face, "CME_NoseLength");
        Check(nose && nose->estimated && nose->origin == "token" &&
                  Near(nose->value, Soft(1.0 * Packs::kTokenScale, Packs::kTokenLimit)),
            "CME_NoseLength matches nose_length by tokens at the conservative scale");
        Check(nose && std::fabs(nose->value) < 0.3,
            "the token value stays below every curated row's scale");
        Check(!face.customMorphs.empty() &&
                  std::any_of(face.notes.begin(), face.notes.end(), [](const std::string& a_note) {
                      return a_note.find("CME_NoseLength matched descriptor nose_length") !=
                             std::string::npos;
                  }),
            "the match is noted");

        // a known slider whose tokens equal a descriptor is not moved
        auto knownCatalog = MakeCatalog({ "AC_Nose_Length", "ABGoam_Nose_Length" }, true);
        const auto knownFace = Run(knownCatalog, "female", R"({"nose_length":1.0})", set);
        Check(knownFace.customMorphs.empty(),
            "AC_ and *Goam_ sliders are known: not moved even when the tokens match");

        // no match, no move
        auto other = MakeCatalog({ "CME_NoseSellionDeep", "ZZZ_Unrelated" }, true);
        const auto otherFace = Run(other, "female", R"({"nose_length":1.0})", set);
        Check(otherFace.customMorphs.empty(), "no token match: nothing moves");

        // a slider a pack covers is not also matched by tokens (no double emit)
        const auto covered = Run(catalog, "female", R"({"cheekbone_height":1.0})", set);
        const auto* height = CustomOf(covered, "EFM_Cheek_Height");
        Check(height && !height->estimated && height->origin == "table",
            "EFM_Cheek_Height comes from the core table, not from tokens");
    }

    void TestMarks()
    {
        std::cout << "[6] marks on the output: origin, estimated, atLimit\n";
        const auto set = Packs::LoadFromPath("../data/packs");
        const auto catalog = MakeCatalog(kHphSliders, true);

        const auto one = Run(catalog, "female", R"({"cheekbone_prominence":1.0})", set);
        const auto* depth = CustomOf(one, "EFM_Cheek_Depth");
        Check(depth && depth->origin == "table" && !depth->estimated && !depth->atLimit,
            "a single descriptor: core table, not estimated, not at limit");
        const auto two = Run(catalog, "female", R"({"cheekbone_prominence":1.0,"cheek_hollow":-1.0})", set);
        const auto* stacked = CustomOf(two, "EFM_Cheek_Depth");
        Check(stacked && stacked->atLimit, "two descriptors stack past the limit: atLimit");
        Check(stacked && std::fabs(stacked->value) < 3.32,
            "the saturated value stays under the limit row");

        const auto plain = MakeCatalog({ "EFM_Cheek_Depth", "CME_NoseLength" }, false);
        const auto estimated = Run(plain, "female", R"({"nose_length":0.5})", set);
        const auto* nose = CustomOf(estimated, "CME_NoseLength");
        Check(nose && nose->estimated && !nose->atLimit, "a token match is estimated and not at limit");
    }

    void TestCandidates()
    {
        std::cout << "[7] ranked head-part candidates (data for B3)\n";
        const auto catalog = MakeCatalog({}, false, 8);
        const auto set = Packs::LoadFromPath("../data/packs");
        const auto spec = Spec::Parse(Json::parse(R"({"spec":1,"identity":{"race":"test","sex":"female"},
            "parts":{"hair":{"keywords":["long","wavy"]}}})"));
        const auto face = Likeness::Resolver::Resolve(spec, catalog, nullptr, &set);
        const auto hair = std::find_if(face.headParts.begin(), face.headParts.end(),
            [](const auto& a_part) { return a_part.slot == "hair"; });
        Check(hair != face.headParts.end() && hair->source == "keyword-match",
            "hair resolved by keyword");
        if (hair == face.headParts.end()) {
            return;
        }
        Check(hair->candidates.size() == Likeness::Resolver::kPartCandidateCount,
            "eight eligible hairs: the best five are carried");
        Check(!hair->candidates.empty() && hair->candidates.front().formIdentifier == hair->formIdentifier &&
                  hair->candidates.front().editorID == hair->editorID,
            "the first candidate is the chosen part");
        bool ordered = true;
        for (std::size_t i = 1; i < hair->candidates.size(); ++i) {
            const auto& previous = hair->candidates[i - 1];
            const auto& current  = hair->candidates[i];
            ordered = ordered && (previous.score > current.score ||
                                     (previous.score == current.score &&
                                         previous.formIdentifier < current.formIdentifier));
        }
        Check(ordered, "candidates are ordered by score, then formIdentifier");
        // D116: "long" is a length phrase, judged by the measure (here the
        // name, no table row) for a +2 bonus; "wavy" is a name hit (+1).
        Check(hair->candidates.front().score == 3 && hair->candidates.back().score == 2,
            "scores: length bonus 2 for every Long name, +1 for the wavy hit");

        auto shuffled = catalog;
        std::reverse(shuffled.headParts.begin(), shuffled.headParts.end());
        const auto again = Likeness::Resolver::Resolve(spec, shuffled, nullptr, &set);
        const auto hair2 = std::find_if(again.headParts.begin(), again.headParts.end(),
            [](const auto& a_part) { return a_part.slot == "hair"; });
        bool same = hair2 != again.headParts.end() &&
                    hair2->candidates.size() == hair->candidates.size();
        for (std::size_t i = 0; same && i < hair->candidates.size(); ++i) {
            same = hair->candidates[i].formIdentifier == hair2->candidates[i].formIdentifier &&
                   hair->candidates[i].score == hair2->candidates[i].score;
        }
        Check(same, "the ranking does not depend on catalog input order");

        const auto brows = std::find_if(face.headParts.begin(), face.headParts.end(),
            [](const auto& a_part) { return a_part.slot == "brows"; });
        Check(brows != face.headParts.end() && brows->candidates.empty(),
            "a race-default part carries no candidates");
    }

    void TestNextMatchAndPayload()
    {
        std::cout << "[7b] next match (parts.<slot>.pick) and the result payload (K7)\n";
        const auto catalog = MakeCatalog({ "CME_NoseLength" }, false, 8);
        const auto set = Packs::LoadFromPath("../data/packs");
        const auto resolve = [&](const char* a_pick) {
            const auto spec = Spec::Parse(Json::parse(std::string(
                R"({"spec":1,"identity":{"race":"test","sex":"female"},"parts":{"hair":{"keywords":["long","wavy"])") +
                a_pick + "}}}"));
            return std::pair{ Likeness::Resolver::Resolve(spec, catalog, nullptr, &set), spec };
        };
        const auto hairOf = [](const ResolvedFace& a_face) {
            return *std::find_if(a_face.headParts.begin(), a_face.headParts.end(),
                [](const auto& a_part) { return a_part.slot == "hair"; });
        };

        const auto [base, baseSpec] = resolve("");
        const auto first = hairOf(base);
        Check(first.chosenIndex == 0, "no pick: the best candidate, chosenIndex 0");

        const auto [zero, zeroSpec] = resolve(R"(,"pick":0)");
        Check(hairOf(zero).formIdentifier == first.formIdentifier, "pick 0 is the same part as no pick");

        const auto [second, secondSpec] = resolve(R"(,"pick":1)");
        const auto secondHair = hairOf(second);
        Check(secondHair.chosenIndex == 1 && secondHair.formIdentifier == first.candidates[1].formIdentifier &&
                  secondHair.formIdentifier != first.formIdentifier,
            "pick 1 chooses the second ranked candidate");
        Check(secondHair.candidates.size() == first.candidates.size() &&
                  secondHair.candidates.front().formIdentifier == first.candidates.front().formIdentifier,
            "the ranked list is the same, only the chosen index moves");

        std::size_t scored = 0;
        for (const auto& candidate : first.candidates) {
            scored += candidate.score > 0 ? 1 : 0;
        }
        const auto [wrapped, wrappedSpec] = resolve(std::format(R"(,"pick":{})", scored).c_str());
        Check(hairOf(wrapped).formIdentifier == first.formIdentifier && hairOf(wrapped).chosenIndex == 0,
            "pick equal to the count wraps to the first");
        const auto [wrapped2, wrapped2Spec] = resolve(std::format(R"(,"pick":{})", scored + 1).c_str());
        Check(hairOf(wrapped2).formIdentifier == first.candidates[1].formIdentifier,
            "pick count+1 wraps to the second");

        const auto [bad, badSpec] = resolve(R"(,"pick":"two")");
        Check(hairOf(bad).formIdentifier == first.formIdentifier &&
                  std::any_of(badSpec.parseWarnings.begin(), badSpec.parseWarnings.end(),
                      [](const auto& a_warning) { return a_warning.find("parts.hair.pick") != std::string::npos; }),
            "a non-integer pick is ignored with a warning");
        const auto [negative, negativeSpec] = resolve(R"(,"pick":-1)");
        Check(hairOf(negative).formIdentifier == first.formIdentifier, "a negative pick is ignored");

        const auto payload = Likeness::ResultPayload::FromFace(second, {}, {});
        const auto& parts = payload["parts"];
        const auto hairJson = std::find_if(parts.begin(), parts.end(),
            [](const Json& a_part) { return a_part["slot"] == "hair"; });
        Check(hairJson != parts.end() && (*hairJson)["chosen"] == 1 &&
                  (*hairJson)["candidates"].size() == scored &&
                  (*hairJson)["candidates"][1]["editorID"] == secondHair.editorID,
            "payload: the hair part carries its candidates and the chosen index");
        const auto brows = std::find_if(parts.begin(), parts.end(),
            [](const Json& a_part) { return a_part["slot"] == "brows"; });
        Check(brows != parts.end() && (*brows)["candidates"].empty(),
            "payload: a race-default part has no candidates (no button)");

        // Marks in the payload.
        const auto plain = MakeCatalog({ "EFM_Cheek_Depth", "CME_NoseLength" }, false);
        const auto marked = Run(plain, "female", R"({"nose_length":0.5})", set);
        const auto markedJson = Likeness::ResultPayload::FromFace(marked, {}, {});
        const auto& custom = markedJson["customMorphs"];
        const auto nose = std::find_if(custom.begin(), custom.end(),
            [](const Json& a_morph) { return a_morph["slider"] == "CME_NoseLength"; });
        Check(nose != custom.end() && (*nose)["estimated"] == true && (*nose)["atLimit"] == false &&
                  (*nose)["origin"] == "token",
            "payload: a token match is estimated, with its origin");
        const auto* noseMorph = CustomOf(marked, "CME_NoseLength");
        Check(noseMorph && Likeness::ResultPayload::MorphLabel(*noseMorph) == "estimated",
            "label: estimated");
        Likeness::Resolver::ResolvedCustomMorph limit;
        limit.atLimit = true;
        Check(Likeness::ResultPayload::MorphLabel(limit) == "at limit", "label: at limit");
        limit.estimated = true;
        Check(Likeness::ResultPayload::MorphLabel(limit) == "estimated, at limit", "label: both");
        Check(Likeness::ResultPayload::MorphLabel({}).empty(), "label: none for an unmarked morph");

        const auto curated = Run(MakeCatalog(kHphSliders, true), "female", R"({"cheekbone_height":1.0})", set);
        const auto curatedJson = Likeness::ResultPayload::FromFace(curated, {}, {});
        bool noneEstimated = true;
        for (const auto& morph : curatedJson["customMorphs"]) {
            noneEstimated = noneEstimated && morph["origin"].get<std::string>() != "token";
        }
        Check(!curatedJson["customMorphs"].empty() && noneEstimated,
            "payload: pack-curated sliders are not marked estimated");
    }

    void TestNoPack()
    {
        std::cout << "[8] no pack loaded: descriptors do not resolve, the rest still does\n";
        const Packs::PackSet empty;
        const auto catalog = MakeCatalog(kHphSliders, true);
        const auto spec = Spec::Parse(Json::parse(R"({"spec":1,"identity":{"race":"test","sex":"female"},
            "shape":{"axes":{"nose_long_short":-0.4},"descriptors":{"jaw_width":1.0}},
            "parts":{"hair":{"keywords":["wavy"]}}})"));
        const auto face = Likeness::Resolver::Resolve(spec, catalog, nullptr, &empty);
        Check(HasUnresolved(face, "shape.descriptors.jaw_width") &&
                  std::any_of(face.unresolved.begin(), face.unresolved.end(), [](const auto& a_item) {
                      return a_item.reason.find("no descriptor pack loaded") != std::string::npos;
                  }),
            "a descriptor is unresolved with the missing-pack reason");
        Check(face.morphs[0] == -0.4f, "an explicit axis still applies");
        Check(std::any_of(face.headParts.begin(), face.headParts.end(),
                  [](const auto& a_part) { return a_part.slot == "hair"; }),
            "head parts still resolve");
        Check(face.customMorphs.empty(), "no pack: no custom morph");
    }

    // Real slider lists: RaceMenu human.ini, the EFM and HPH slider inis.
    void TestRealSliders()
    {
        std::cout << "[9] token layer over the real slider inis (RaceMenu, EFM, HPH)\n";
        namespace Sliders = Likeness::SliderCatalog;
        const auto slurp = [](const std::string& a_path) {
            std::ifstream stream(a_path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        };
        const std::string root = "tests/fixtures/tri/";
        const std::vector<std::string> files = {
            "tests/fixtures/racemenu_human.ini",
            root + "efm/actors/character/facegenmorphs/Expressive Facegen Morphs.esl/sliders/human.ini",
            root + "hph/actors/character/facegenmorphs/high poly head.esm/sliders/argonian.ini",
            root + "hph/actors/character/facegenmorphs/high poly head.esm/sliders/beast.ini",
        };
        std::vector<std::string> sliders;
        for (const auto& file : files) {
            const auto text = slurp(file);
            if (text.empty()) {
                std::cout << "SKIP: " << file << " not present (third-party fixtures, not redistributed)\n";
                return;
            }
            const auto sets = Sliders::ParseSlidersIni(text);
            Sliders::MergeSliderNames(sliders, sets.female);
        }
        std::sort(sliders.begin(), sliders.end());
        sliders.erase(std::unique(sliders.begin(), sliders.end()), sliders.end());

        const auto set = Packs::LoadFromPath("../data/packs");
        const auto catalog = MakeCatalog(sliders, true);
        const auto active = Packs::Activate(set, catalog, catalog.races[0].female, true);

        const auto knownInList = std::count_if(sliders.begin(), sliders.end(),
            [&](const std::string& a_name) { return active.IsKnown(a_name); });
        // Measured: the redistributed slider inis carry none (AC_ and the
        // *Goam_ sliders come from other mods); the synthetic check in [5]
        // covers the behavior, this line records the count.
        std::cout << "  known-without-scale sliders in these fixtures: " << knownInList << "\n";

        std::set<std::string> viaToken;
        std::set<std::string> viaPack;
        bool knownMoved = false;
        bool keyed = true;
        std::vector<std::string> descriptors = Packs::VocabularyDescriptors(set);
        descriptors.insert(descriptors.end(), { "lash_length" });
        for (const auto& descriptor : descriptors) {
            const auto face = Run(catalog, "female", ("{\"" + descriptor + "\":1.0}").c_str(), set);
            for (const auto& morph : face.customMorphs) {
                knownMoved = knownMoved || active.IsKnown(morph.slider);
                if (morph.estimated) {
                    viaToken.insert(morph.slider);
                    keyed = keyed && Packs::SliderTokenKey(morph.slider) ==
                                         Packs::DescriptorTokenKey(descriptor);
                } else {
                    viaPack.insert(morph.slider);
                }
            }
        }
        std::cout << "  measured: " << sliders.size() << " distinct female sliders; "
                  << viaPack.size() << " moved by a pack row, " << viaToken.size()
                  << " moved by the token layer:\n    ";
        for (const auto& name : viaToken) {
            std::cout << name << " ";
        }
        std::cout << "\n";
        Check(!knownMoved, "no known-without-scale slider is moved by any descriptor");
        Check(keyed, "every token match has the same token set as its descriptor");
        Check(!viaPack.empty(), "pack rows move real sliders");
    }
}

int main()
{
    std::cout << "packs_tests - K5 unit suite\n";
    TestParsing();
    TestActivation();
    TestTokenKeys();
    TestHphRanges();
    TestTokenLayer();
    TestMarks();
    TestCandidates();
    TestNextMatchAndPayload();
    TestNoPack();
    TestRealSliders();
    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES") << " (" << (g_checks - g_failures) << "/"
              << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}
