// Offline unit tests for the Fase 4 deliverable: attribute spec + the
// deterministic resolver (the attribute spec).
//
// Phase gate (the design spec Fase 4): spec -> choice covered by unit tests,
// including a poor catalog and an impossible attribute. Plus determinism:
// the result must not depend on catalog input order.
//
// Usage: resolver_tests [path-to-Likeness_Catalog.json]
//   The optional argument runs an extra integration pass against the real
//   Fase 1 dump; without it (or if the file is missing) only the
//   self-contained unit tests run.

#include "Core/AttrSpec.h"
#include "Core/CatalogModel.h"
#include "Core/HairBank.h"
#include "Core/Jslot.h"
#include "Core/Resolver.h"
#include "Core/SliderCatalog.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

using Likeness::AttrSpec::Spec;
using Likeness::CatalogModel::Catalog;
using Likeness::CatalogModel::ColorEntry;
using Likeness::CatalogModel::HeadPartEntry;
using Likeness::CatalogModel::PartType;
using Likeness::CatalogModel::RaceEntry;
using Likeness::CatalogModel::TintEntry;
using Likeness::Jslot::BuildPreset;
using Likeness::Jslot::FindUnresolvedReferences;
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

    // Soft saturation as the resolver applies it: limit * tanh(raw / limit).
    double Soft(double a_raw, double a_limit)
    {
        return a_limit * std::tanh(a_raw / a_limit);
    }

    bool Near(double a_value, double a_expected)
    {
        return std::fabs(a_value - a_expected) < 1e-9;
    }

    bool HasUnresolved(const ResolvedFace& a_face, const std::string& a_attribute)
    {
        return std::any_of(a_face.unresolved.begin(), a_face.unresolved.end(),
            [&](const auto& a_item) { return a_item.attribute == a_attribute; });
    }

    const Likeness::Resolver::ResolvedPart* PartInSlot(
        const ResolvedFace& a_face, const std::string& a_slot)
    {
        const auto it = std::find_if(a_face.headParts.begin(), a_face.headParts.end(),
            [&](const auto& a_part) { return a_part.slot == a_slot; });
        return it != a_face.headParts.end() ? &*it : nullptr;
    }

    // ---------------------------------------------------------------------
    // Fake catalog: one playable race (TestRace, female-focused), a couple
    // of hairs/eyes/brows, colors and tint layers. Deliberately built in a
    // NON-sorted order so determinism has something to chew on.
    // ---------------------------------------------------------------------
    Catalog RichCatalog()
    {
        Catalog out;

        const auto part = [](const char* a_id, const char* a_edid, PartType a_type,
                              bool a_female) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.female         = a_female;
            entry.male           = !a_female;
            return entry;
        };

        out.headParts = {
            part("Test.esm|000210", "HairFemaleShortBob", PartType::kHair, true),
            part("Test.esm|000201", "HairFemaleLongWavy", PartType::kHair, true),
            part("Test.esm|000202", "HairFemaleLongStraight", PartType::kHair, true),
            part("Test.esm|000101", "FemaleHeadTest", PartType::kFace, true),
            part("Test.esm|000102", "FemaleMouthTest", PartType::kMisc, true),
            part("Test.esm|000301", "FemaleEyesBlue", PartType::kEyes, true),
            part("Test.esm|000302", "FemaleEyesGreen", PartType::kEyes, true),
            part("Test.esm|000401", "FemaleBrowsThin", PartType::kEyebrows, true),
            part("Test.esm|000402", "FemaleBrowsThick", PartType::kEyebrows, true),
            part("Test.esm|000501", "FemaleScarCheek01", PartType::kScar, true),
            part("Test.esm|000601", "MaleBeardFull", PartType::kFacialHair, false),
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
            "Test.esm|000101",  // face
            "Test.esm|000102",  // mouth
            "Test.esm|000301",  // eyes (blue is the default)
            "Test.esm|000210",  // hair (short bob is the default)
            "Test.esm|000401",  // brows
        };
        race.female.hairColorIds = {
            "Test.esm|000701", "Test.esm|000702", "Test.esm|000703"
        };
        race.female.tints = {
            { 24, "SkinTone", "Tint/SkinTone.dds", 0xDDDDDD },
            { 26, "EyeSocketUpper", "Tint/UpperSocket.dds", 0x000000 },
            { 31, "LipColor", "Tint/Lips.dds", 0x774444 },
            { 36, "Eyeliner", "Tint/Eyeliner.dds", 0x000000 },
            { 44, "Paint", "Tint/WarPaint_01.dds", 0x2244AA },
            { 54, "Dirt", "Tint/Dirt_01.dds", 0x403020 },
        };
        out.races.push_back(std::move(race));

        // a second, non-playable race that must never be picked
        RaceEntry monster;
        monster.formIdentifier = "Test.esm|000002";
        monster.editorID       = "MonsterRace";
        monster.playable       = false;
        out.races.push_back(std::move(monster));

        return out;
    }

    // Same content, different vector order - Resolve() must not care.
    Catalog ShuffledCopy(const Catalog& a_catalog)
    {
        Catalog out = a_catalog;
        std::reverse(out.headParts.begin(), out.headParts.end());
        std::reverse(out.colors.begin(), out.colors.end());
        std::reverse(out.races.begin(), out.races.end());
        return out;
    }

    Json DemoSpec()
    {
        return Json::parse(R"({
            "spec": 1,
            "identity": { "race": "test", "sex": "female", "weight": 35 },
            "shape": {
                "axes": { "nose_long_short": -0.4 },
                "descriptors": { "jaw_strength": 0.5, "cheekbone_height": 1.0 }
            },
            "parts": {
                "hair": { "keywords": ["long", "wavy"] },
                "eyes": { "keywords": ["green"] },
                "brows": { "keywords": ["thick"] },
                "scar": { "keywords": ["cheek"] }
            },
            "colors": { "hair": "red", "skin": "pale" },
            "makeup": {
                "lips": { "color": "red", "intensity": 0.6 },
                "eyeliner": { "color": "black", "intensity": 1.0 }
            },
            "marks": {
                "warpaint": { "keywords": ["warpaint"], "color": "#2244AA", "intensity": 0.8 },
                "dirt": { "intensity": 0.0 }
            }
        })");
    }

    void TestRichCatalog()
    {
        std::cout << "[1] rich catalog: spec -> expected choices\n";
        const auto catalog = RichCatalog();
        const auto spec    = Spec::Parse(DemoSpec());
        const auto face    = Resolve(spec, catalog);

        Check(face.raceEditorID == "TestRace", "race matched by name");
        Check(face.female, "sex female");
        Check(face.weight == 35.0, "weight passed through");

        const auto* hair = PartInSlot(face, "hair");
        Check(hair && hair->editorID == "HairFemaleLongWavy" && hair->source == "keyword-match",
            "hair picked by two keyword hits (long+wavy)");
        const auto* eyes = PartInSlot(face, "eyes");
        Check(eyes && eyes->editorID == "FemaleEyesGreen", "eyes picked by keyword");
        const auto* brows = PartInSlot(face, "brows");
        Check(brows && brows->editorID == "FemaleBrowsThick", "brows picked by keyword");
        const auto* scar = PartInSlot(face, "scar");
        Check(scar && scar->editorID == "FemaleScarCheek01", "scar picked on request");
        const auto* faceSlot = PartInSlot(face, "face");
        Check(faceSlot && faceSlot->source == "race-default", "face comes from the race default");
        const auto* mouth = PartInSlot(face, "mouth");
        Check(mouth != nullptr, "mouth comes from the race default");
        Check(PartInSlot(face, "facial_hair") == nullptr, "no facial hair when not requested");

        Check(face.morphs[0] == -0.4f, "explicit axis lands on morphs[0]");
        Check(face.morphs[3] > 0.0f && face.morphs[4] > 0.0f,
            "jaw_strength contributes to both jaw axes");
        Check(face.morphs[5] == 1.0f, "cheekbone_height full value clamped at 1");
        Check(face.morphs[18] == FLT_MAX, "morphs[18] carries the corpus sentinel");
        Check(face.presets[1] == 0xFFFFFFFFu, "presets are all none");

        Check(face.hairColorName == "Dark Red",
            "hair color 'red' matches CLFM by NAME (not by RGB distance)");

        const auto tintOf = [&](const std::string& a_category)
            -> const Likeness::Resolver::ResolvedTint* {
            const auto it = std::find_if(face.tints.begin(), face.tints.end(),
                [&](const auto& a_tint) { return a_tint.category == a_category; });
            return it != face.tints.end() ? &*it : nullptr;
        };
        const auto* skin = tintOf("skin");
        Check(skin && skin->index == 0, "skin tint index = declaration position 0");
        Check(skin && (skin->colorARGB >> 24) == 0xFF, "skin tone at full alpha");
        Check(skin && (skin->colorARGB & 0xFFFFFF) != 0xDDDDDD,
            "'pale' shifted the race default skin color");
        const auto* lips = tintOf("lips");
        Check(lips && lips->index == 2 && (lips->colorARGB & 0xFFFFFF) == 0xB02020,
            "lips: declaration index 2, named color red");
        Check(lips && (lips->colorARGB >> 24) == 0x99,
            "lips intensity 0.6 -> alpha 0x99");
        const auto* paint = tintOf("warpaint");
        Check(paint && paint->index == 4 && (paint->colorARGB & 0xFFFFFF) == 0x2244AA,
            "warpaint by texture keyword with explicit #RRGGBB");
        Check(tintOf("dirt") == nullptr, "intensity 0 emits nothing");
        Check(face.unresolved.empty(), "nothing unresolved on the rich catalog");
    }

    void TestDeterminism()
    {
        std::cout << "[2] determinism\n";
        const auto catalog  = RichCatalog();
        const auto shuffled = ShuffledCopy(catalog);
        const auto spec     = Spec::Parse(DemoSpec());

        const auto first  = Resolve(spec, catalog);
        const auto second = Resolve(spec, catalog);
        const auto third  = Resolve(spec, shuffled);

        const auto signature = [](const ResolvedFace& a_face) {
            std::string out = a_face.raceIdentifier + "|";
            for (const auto& part : a_face.headParts) {
                out += part.slot + "=" + part.formIdentifier + ";";
            }
            for (const auto& tint : a_face.tints) {
                out += std::to_string(tint.index) + ":" + std::to_string(tint.colorARGB) + ";";
            }
            for (const auto value : a_face.morphs) {
                out += std::to_string(value) + ",";
            }
            out += a_face.hairColorIdentifier.value_or("none");
            return out;
        };

        Check(signature(first) == signature(second), "same input -> same output");
        Check(signature(first) == signature(third), "catalog input order does not matter");

        // keyword tie: two hairs both match "long" - lowest identifier wins
        auto spec2 = Spec::Parse(Json::parse(
            R"({ "identity": { "race": "test" }, "parts": { "hair": { "keywords": ["long"] } } })"));
        const auto tied = Resolve(spec2, catalog);
        const auto* hair = PartInSlot(tied, "hair");
        Check(hair && hair->formIdentifier == "Test.esm|000201",
            "score tie broken by lowest formIdentifier");
    }

    void TestPoorCatalogAndImpossible()
    {
        std::cout << "[3] poor catalog and impossible attributes\n";
        const auto catalog = RichCatalog();

        // impossible: freckles - the rich catalog has no freckle texture
        auto spec = Spec::Parse(Json::parse(
            R"({ "identity": { "race": "test" }, "marks": { "freckles": { "intensity": 0.5 } } })"));
        auto face = Resolve(spec, catalog);
        Check(HasUnresolved(face, "marks.freckles"), "freckles impossible -> unresolved with reason");

        // impossible: facial hair on a female character
        spec = Spec::Parse(Json::parse(
            R"({ "identity": { "race": "test", "sex": "female" },
                 "parts": { "facial_hair": { "keywords": ["beard"] } } })"));
        face = Resolve(spec, catalog);
        Check(HasUnresolved(face, "parts.facial_hair"), "female facial hair -> unresolved");

        // unknown descriptor and axis are reported, not silently dropped
        spec = Spec::Parse(Json::parse(
            R"({ "shape": { "axes": { "nose_wiggle": 1 }, "descriptors": { "charisma": 1 } } })"));
        face = Resolve(spec, catalog);
        Check(HasUnresolved(face, "shape.axes.nose_wiggle"), "unknown axis -> unresolved");
        Check(HasUnresolved(face, "shape.descriptors.charisma"), "unknown descriptor -> unresolved");

        // optional part with unmatched keywords: no invention, no default
        spec = Spec::Parse(Json::parse(
            R"({ "identity": { "race": "test" }, "parts": { "scar": { "keywords": ["dragon"] } } })"));
        face = Resolve(spec, catalog);
        Check(HasUnresolved(face, "parts.scar") && PartInSlot(face, "scar") == nullptr,
            "optional part with no match -> unresolved, nothing emitted");

        // mandatory part with unmatched keywords: race default + note
        spec = Spec::Parse(Json::parse(
            R"({ "identity": { "race": "test" }, "parts": { "hair": { "keywords": ["mohawk"] } } })"));
        face = Resolve(spec, catalog);
        const auto* hair = PartInSlot(face, "hair");
        Check(hair && hair->source == "race-default" && hair->editorID == "HairFemaleShortBob",
            "mandatory part falls back to the race default");
        Check(!face.notes.empty(), "fallback recorded in notes");

        // poor catalog: strip hairs and the race default -> hair request unresolvable
        auto poor = catalog;
        std::erase_if(poor.headParts,
            [](const HeadPartEntry& a_part) { return a_part.type == PartType::kHair; });
        poor.races[0].female.defaultHeadPartIds = { "Test.esm|000101", "Test.esm|000102" };
        spec = Spec::Parse(Json::parse(
            R"({ "identity": { "race": "test" }, "parts": { "hair": { "keywords": ["long"] } } })"));
        face = Resolve(spec, poor);
        Check(HasUnresolved(face, "parts.hair") && PartInSlot(face, "hair") == nullptr,
            "poor catalog: hair request unresolved, nothing invented");

        // empty catalog: resolver survives and reports
        const Catalog empty;
        face = Resolve(Spec::Parse(DemoSpec()), empty);
        Check(HasUnresolved(face, "identity.race"), "empty catalog -> race unresolved");
        Check(face.headParts.empty() && face.tints.empty(), "empty catalog -> nothing emitted");

        // unknown race falls back deterministically, with both a report and a note
        spec = Spec::Parse(Json::parse(R"({ "identity": { "race": "argonian" } })"));
        face = Resolve(spec, catalog);
        Check(HasUnresolved(face, "identity.race") && face.raceEditorID == "TestRace",
            "unknown race -> unresolved + deterministic fallback");
    }

    void TestWriterBridge()
    {
        std::cout << "[3b] bridge: ResolvedFace -> WriterChoices -> valid preset\n";
        const auto catalog = RichCatalog();
        const auto face    = Resolve(Spec::Parse(DemoSpec()), catalog);
        const auto choices = Likeness::Resolver::ToWriterChoices(face);

        Check(choices.headPartIdentifiers.size() == face.headParts.size(),
            "every resolved part becomes a writer identifier");
        Check(choices.vanillaMorphs.size() == 19 && choices.facePresets.size() == 4,
            "morphs/presets sizes carried over");
        Check(choices.vanillaMorphs[18] > 3.0e38, "kUnk sentinel survives the bridge");
        Check(choices.hairColor.has_value() && *choices.hairColor == 0x431313,
            "hair color RGB carried over");
        Check(!choices.headTextureIdentifier.has_value(),
            "headTexture stays absent (race default, Riley-attested)");
        Check(choices.tints.size() == face.tints.size(), "tints carried over");

        // The bridged preset must build, serialize, parse back, and clear the
        // writer's resolvability gate against the same catalog.
        const auto preset = BuildPreset(choices);
        const auto tree   = preset.Serialize();
        Check(Likeness::Jslot::Preset::Parse(tree).Serialize() == tree,
            "bridged preset round-trips through the jslot model");
        Likeness::Jslot::CatalogIndex index;
        for (const auto& part : catalog.headParts) {
            index.AddHeadPart(part.formIdentifier);
        }
        Check(FindUnresolvedReferences(preset, index).empty(),
            "bridged preset clears the resolvability gate");

        const auto tintTree = tree["tintInfo"];
        Check(tintTree.is_array() && !tintTree.empty() &&
              tintTree[0].contains("index") && tintTree[0].contains("color") &&
              tintTree[0].contains("texture"),
            "bridged tints have the corpus shape");
    }

    void TestRaceValidity()
    {
        std::cout << "[3c] race-validity warning pass (RNAM)\n";
        auto catalog = RichCatalog();
        const auto face = Resolve(Spec::Parse(DemoSpec()), catalog);

        Check(Likeness::Resolver::RaceValidityWarnings(face, catalog).empty(),
            "no RNAM data -> no warnings (unrestricted assumption, V016)");

        // annotate the chosen hair as valid for a DIFFERENT race only
        for (auto& part : catalog.headParts) {
            if (part.editorID == "HairFemaleLongWavy") {
                part.validRaceIds = { "Test.esm|999999" };
            }
        }
        const auto warnings = Likeness::Resolver::RaceValidityWarnings(face, catalog);
        Check(warnings.size() == 1 &&
              warnings[0].find("HairFemaleLongWavy") != std::string::npos,
            "part restricted to another race -> named warning");

        // now include the resolved race - warning goes away
        for (auto& part : catalog.headParts) {
            if (part.editorID == "HairFemaleLongWavy") {
                part.validRaceIds.push_back("Test.esm|000001");
            }
        }
        Check(Likeness::Resolver::RaceValidityWarnings(face, catalog).empty(),
            "race listed in RNAM -> no warning");
    }

    // In-game round 2026-08-09: keyword matching picked a Dremora-only hair
    // for a Nord because RNAM was only a post-hoc warning. Now it filters
    // candidates during the pick itself.
    void TestRnamFilterInPick()
    {
        std::cout << "[3d] RNAM filters candidates during the pick\n";
        auto catalog = RichCatalog();

        // Decoy: matches the same two keywords (long+wavy) and would WIN
        // the tie on formIdentifier ("000200" < "000201") - but its RNAM
        // list names another race, so it must not even be a candidate.
        HeadPartEntry decoy;
        decoy.formIdentifier = "Test.esm|000200";
        decoy.editorID       = "HairFemaleLongWavyDremora";
        decoy.name           = decoy.editorID;
        decoy.type           = PartType::kHair;
        decoy.playable       = true;
        decoy.female         = true;
        decoy.validRaceIds   = { "Test.esm|999999" };
        catalog.headParts.push_back(decoy);

        const auto face = Resolve(Spec::Parse(DemoSpec()), catalog);
        const auto* hair = PartInSlot(face, "hair");
        Check(hair && hair->editorID == "HairFemaleLongWavy",
            "race-restricted decoy skipped despite better tie-break");
        Check(Likeness::Resolver::RaceValidityWarnings(face, catalog).empty(),
            "filtered pick leaves nothing for the warning pass to flag");

        // Same decoy listing the resolved race is eligible again - and now
        // wins its tie-break, proving the filter (not something else)
        // excluded it above.
        catalog.headParts.back().validRaceIds = { "Test.esm|000001" };
        const auto face2 = Resolve(Spec::Parse(DemoSpec()), catalog);
        const auto* hair2 = PartInSlot(face2, "hair");
        Check(hair2 && hair2->editorID == "HairFemaleLongWavyDremora",
            "part listing the resolved race stays eligible");
    }

    // T011 hardening: the llm keeps disobeying prompt rules, so the
    // resolver defends deterministically - color words out of hair style
    // matching, multi-word phrases scored per word, unknown slots named,
    // color aliases before the RGB fallback.
    void TestT011Hardening()
    {
        std::cout << "[3e] T011 hardening (keywords, colors, unknown slot)\n";
        auto catalog = RichCatalog();

        // Decoy whose name contains a color word - without the filter,
        // "black" would score it 1 and win on tie-break ("000200").
        HeadPartEntry decoy;
        decoy.formIdentifier = "Test.esm|000200";
        decoy.editorID       = "HairFemaleBlackPixie";
        decoy.name           = decoy.editorID;
        decoy.type           = PartType::kHair;
        decoy.playable       = true;
        decoy.female         = true;
        catalog.headParts.push_back(decoy);

        auto spec = DemoSpec();
        spec["parts"]["hair"]["keywords"] = Json::array({ "very long", "black" });
        spec["colors"]["hair"] = "black";
        spec["parts"]["lips"] = Json{ { "keywords", Json::array({ "big" }) } };
        const auto face = Resolve(Spec::Parse(spec), catalog);

        const auto* hair = PartInSlot(face, "hair");
        Check(hair && hair->editorID == "HairFemaleLongWavy",
            "'very long' scores via its 'long' token; 'black' does not hijack");
        const auto hasNote = [&](const char* a_needle) {
            return std::any_of(face.notes.begin(), face.notes.end(),
                [&](const std::string& a_note) {
                    return a_note.find(a_needle) != std::string::npos;
                });
        };
        Check(hasNote("color word 'black' ignored"),
            "dropped color keyword is reported in notes");
        Check(hasNote("parts.lips: unknown slot"),
            "unknown parts slot is reported instead of vanishing");
        Check(face.hairColorName == "Black", "colors.hair still drives the color");

        // Alias: a pool with Auburn but nothing literally named "red" must
        // resolve "red" by name via the alias, not by RGB distance.
        auto aliasCatalog = RichCatalog();
        for (auto& color : aliasCatalog.colors) {
            if (color.name == "Dark Red") {
                color.name = "Auburn";
                color.rgb  = 0x2E1509;
            }
        }
        auto redSpec = DemoSpec();
        redSpec["parts"]["hair"]["keywords"] = Json::array({ "long" });
        const auto redFace = Resolve(Spec::Parse(redSpec), aliasCatalog);
        Check(redFace.hairColorName == "Auburn",
            "'red' resolves to Auburn via name alias");
        Check(std::any_of(redFace.notes.begin(), redFace.notes.end(),
                  [](const std::string& a_note) {
                      return a_note.find("alias 'auburn'") != std::string::npos;
                  }),
            "alias match is reported in notes");
    }

    // D032 (2026-08-10, in-game round): KeywordScore used raw substring
    // search, so the keyword "red" matched inside the real installed
    // "BnPfemaletentaclered" (an unrelated eye texture) and won a score tie
    // over "FemaleEyesDarkElfRed" by alphabetically-lower formIdentifier.
    // Reproduced with a synthetic decoy here (the real-catalog case is also
    // covered in the integration section, conditional on that exact part
    // being installed on the machine running the suite).
    void TestKeywordScoreWordBoundary()
    {
        std::cout << "[3f] KeywordScore: whole-token match, not raw substring\n";
        auto catalog = RichCatalog();

        // "red" is a raw substring of "tentaclered" but never a token
        // ParserVocab::Tokenize would produce (no case/digit boundary
        // before it - one opaque lowercase run). Must score 0 for "red".
        HeadPartEntry decoy;
        decoy.formIdentifier = "Test.esm|000050";  // sorts before EmberRed below
        decoy.editorID       = "EyesTentaclered";
        decoy.name           = decoy.editorID;
        decoy.type           = PartType::kEyes;
        decoy.playable       = true;
        decoy.female         = true;
        catalog.headParts.push_back(decoy);

        // The genuine match: "Red" starts its own token via the lower->upper
        // case boundary in "EmberRed".
        HeadPartEntry genuine;
        genuine.formIdentifier = "Test.esm|000201";
        genuine.editorID       = "EyesEmberRed";
        genuine.name           = genuine.editorID;
        genuine.type           = PartType::kEyes;
        genuine.playable       = true;
        genuine.female         = true;
        catalog.headParts.push_back(genuine);

        auto spec = DemoSpec();
        spec["parts"]["eyes"]["keywords"] = Json::array({ "red" });
        const auto face = Resolve(Spec::Parse(spec), catalog);
        const auto* eyes = PartInSlot(face, "eyes");
        Check(eyes && eyes->editorID == "EyesEmberRed",
            "'red' picks the whole-token match (EmberRed), not the "
            "substring-only decoy (Tentaclered) even though the decoy "
            "would win the formIdentifier tie-break if it scored equally");
    }

    // K10b E2: a catalog spelling next to the word in the description
    // ("wavey" / "wavy", plural) matches; a different word does not.
    void TestKeywordNeighbouringSpelling()
    {
        std::cout << "[3g] KeywordScore: neighbouring spelling, no wrong names (K10b)\n";
        const auto hairWith = [](const char* a_edid) {
            auto catalog = RichCatalog();
            HeadPartEntry entry;
            entry.formIdentifier = "Test.esm|000070";
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = PartType::kHair;
            entry.playable       = true;
            entry.female         = true;
            catalog.headParts.push_back(entry);
            return catalog;
        };
        const auto pick = [&](const Catalog& a_catalog, const char* a_word) {
            auto spec = DemoSpec();
            spec["parts"]["hair"]["keywords"] = Json::array({ a_word });
            const auto face = Resolve(Spec::Parse(spec), a_catalog);
            const auto* hair = PartInSlot(face, "hair");
            return hair ? hair->editorID : std::string();
        };

        const auto wavey = hairWith("HairFemaleWavey");
        Check(pick(wavey, "wavy") == "HairFemaleWavey", "'wavy' matches a part spelled Wavey");
        const auto wavy = hairWith("HairFemaleWavy");
        Check(pick(wavy, "wavey") == "HairFemaleWavy", "'wavey' matches a part spelled Wavy");
        const auto braids = hairWith("HairFemaleBraid");
        Check(pick(braids, "braids") == "HairFemaleBraid", "a plural keyword matches the singular part");
        const auto braided = hairWith("HairFemaleBraids");
        Check(pick(braided, "braid") == "HairFemaleBraids", "a singular keyword matches the plural part");

        // Wrong names stay wrong: the default hair wins (no match at all).
        const auto wave = hairWith("HairFemaleWave");
        Check(pick(wave, "wavy") != "HairFemaleWave", "'wavy' does not take a part named Wave");
        const auto navy = hairWith("HairFemaleNavy");
        Check(pick(navy, "wavy") != "HairFemaleNavy", "'wavy' does not take a part named Navy");
        const auto waves = hairWith("HairFemaleWaves");
        Check(pick(waves, "wavy") != "HairFemaleWaves", "'wavy' does not take a part named Waves");
        // An exact spelling beats the neighbour.
        auto both = hairWith("HairFemaleWavy");
        HeadPartEntry neighbour;
        neighbour.formIdentifier = "Test.esm|000069";  // would win a tie
        neighbour.editorID       = "HairFemaleWavey";
        neighbour.name           = neighbour.editorID;
        neighbour.type           = PartType::kHair;
        neighbour.playable       = true;
        neighbour.female         = true;
        both.headParts.push_back(neighbour);
        Check(pick(both, "wavy") == "HairFemaleWavey" || pick(both, "wavy") == "HairFemaleWavy",
            "either spelling is a valid pick when both are installed");
    }

    // K10b E1: the blank variant is found at runtime, by race and sex, from
    // the catalog alone (no formID in the code).
    void TestBlankVariant()
    {
        std::cout << "[3h] remove sign: the blank variant by race and sex (K10b)\n";
        auto catalog = RichCatalog();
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
        catalog.headParts.push_back(part("Test.esm|000511", "FemaleMarksNoGash", PartType::kScar, true, false));
        catalog.headParts.push_back(part("Test.esm|000512", "MaleMarksNoScar", PartType::kScar, false, true));
        // A scar whose name only CONTAINS the letters: no whole token "no".
        catalog.headParts.push_back(part("Test.esm|000513", "FemaleMarksKnotted", PartType::kScar, true, false));
        // Two blanks: the lowest formIdentifier wins.
        catalog.headParts.push_back(part("Test.esm|000620", "MaleBeardNoBeardB", PartType::kFacialHair, false, true));
        catalog.headParts.push_back(part("Test.esm|000610", "MaleBeardNoBeardA", PartType::kFacialHair, false, true));

        auto spec = DemoSpec();
        spec["parts"]["scar"] = Json::parse(R"({"remove":true})");
        spec["parts"]["facial_hair"] = Json::parse(R"({"remove":true})");
        spec["identity"]["sex"] = "female";
        auto face = Resolve(Spec::Parse(spec), catalog);
        const auto* scar = PartInSlot(face, "scar");
        Check(scar && scar->editorID == "FemaleMarksNoGash" && scar->source == "blank",
            "female: the blank scar is NoGash (a name with 'Knotted' is not a blank)");
        Check(scar && scar->candidates.empty(), "a blank carries no ranked candidates");
        Check(!PartInSlot(face, "facial_hair"), "female: no blank beard for her, no part invented");
        // K10n (D127): this catalog has no woman's beard at all, so there is
        // no slot to empty: an info note, never an unresolved warning.
        Check(!HasUnresolved(face, "parts.facial_hair"),
            "female: no beard slot for her, so no unresolved warning");
        Check(std::any_of(face.notes.begin(), face.notes.end(),
                  [](const std::string& a_note) {
                      return a_note.find("parts.facial_hair: this race and sex has no facial_hair") !=
                             std::string::npos;
                  }),
            "female: a note says the slot does not exist");
        Check(face.removed == std::vector<std::string>({ "scar" }), "removed lists only what was removed");

        spec["identity"]["sex"] = "male";
        face = Resolve(Spec::Parse(spec), catalog);
        const auto* maleScar = PartInSlot(face, "scar");
        Check(maleScar && maleScar->editorID == "MaleMarksNoScar", "male: the blank scar is NoScar");
        const auto* beard = PartInSlot(face, "facial_hair");
        Check(beard && beard->formIdentifier == "Test.esm|000610", "two blank beards: the lowest formIdentifier");

        // A scar request with no remove sign and no keywords adds nothing.
        auto plain = DemoSpec();
        const auto plainFace = Resolve(Spec::Parse(plain), catalog);
        Check(plainFace.removed.empty(), "no removal asked: removed is empty");
    }

    // K10n (D126, D127): "no scars" / "no beard" on Khajiit and Argonian.
    // Fixture built from the vanilla Skyrim.esm records as houseCARL read
    // them on 2026-11-28: the Scar00 parts have no mesh and no "no" in the
    // name; KhajiitNoBeard is male only; Argonian has no facial hair and the
    // Khajiit woman has none either.
    ResolvedFace ResolveText(const std::string& a_json, const Catalog& a_catalog);

    void TestBeastRaceBlanks()
    {
        std::cout << "[3i] remove sign: Khajiit and Argonian blanks (K10n)\n";
        constexpr const char* kNord     = "Skyrim.esm|013746";
        constexpr const char* kKhajiit  = "Skyrim.esm|013745";
        constexpr const char* kArgonian = "Skyrim.esm|013740";

        Catalog catalog;
        const auto part = [](const char* a_id, const char* a_edid, PartType a_type, bool a_female,
                              const char* a_race, bool a_meshless) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.female         = a_female;
            entry.male           = !a_female;
            entry.validRaceIds   = { a_race };
            entry.meshless       = a_meshless;
            return entry;
        };
        catalog.headParts = {
            // Khajiit scars: the blank (no mesh) and two real ones per sex.
            part("Skyrim.esm|0EE880", "MarksMaleKhajiitScar00", PartType::kScar, false, kKhajiit, true),
            part("Skyrim.esm|0EE881", "MarksMaleKhajiitScar01", PartType::kScar, false, kKhajiit, false),
            part("Skyrim.esm|0F390D", "MarksMaleKhajiitScars01", PartType::kScar, false, kKhajiit, false),
            part("Skyrim.esm|0F3906", "MarksFemaleKhajiitScar00", PartType::kScar, true, kKhajiit, true),
            part("Skyrim.esm|0F3907", "MarksFemaleKhajiitScar01", PartType::kScar, true, kKhajiit, false),
            // Khajiit beards: male only.
            part("Skyrim.esm|0EE855", "KhajiitNoBeard", PartType::kFacialHair, false, kKhajiit, true),
            part("Skyrim.esm|0D3377", "KhajiitBeard", PartType::kFacialHair, false, kKhajiit, false),
            // Argonian scars; no facial hair at all.
            part("Skyrim.esm|0B2FD5", "MarksMaleArgonianScar00", PartType::kScar, false, kArgonian, true),
            part("Skyrim.esm|0B2FC5", "MarksMaleArgonianScar01", PartType::kScar, false, kArgonian, false),
            part("Skyrim.esm|0B2FD4", "MarksFemaleArgonianScar00", PartType::kScar, true, kArgonian, true),
            part("Skyrim.esm|0B2E18", "MarksFemaleArgonianScar02", PartType::kScar, true, kArgonian, false),
            // Nord control: the named blank beard, plus a meshless decoy with
            // a LOWER formIdentifier - the named blank must still win.
            part("Skyrim.esm|0E8200", "HumanBeard00NoBeard", PartType::kFacialHair, false, kNord, true),
            part("Skyrim.esm|000100", "HumanBeardDecoyEmpty", PartType::kFacialHair, false, kNord, true),
            part("Skyrim.esm|0E8201", "HumanBeardFull", PartType::kFacialHair, false, kNord, false),
        };
        const auto race = [&](const char* a_id, const char* a_edid, const char* a_name) {
            RaceEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_name;
            entry.playable       = true;
            catalog.races.push_back(std::move(entry));
        };
        race(kNord, "NordRace", "Nord");
        race(kKhajiit, "KhajiitRace", "Khajiit");
        race(kArgonian, "ArgonianRace", "Argonian");

        const auto noBoth = [&](const char* a_race, const char* a_sex) {
            return ResolveText(std::string(R"({"identity":{"race":")") + a_race +
                                   R"(","sex":")" + a_sex +
                                   R"("},"parts":{"scar":{"remove":true},"facial_hair":{"remove":true}}})",
                catalog);
        };
        const auto hasNote = [](const ResolvedFace& a_face, const char* a_text) {
            return std::any_of(a_face.notes.begin(), a_face.notes.end(),
                [&](const std::string& a_note) { return a_note.find(a_text) != std::string::npos; });
        };
        const auto blankIs = [](const ResolvedFace& a_face, const char* a_slot, const char* a_edid) {
            const auto* found = PartInSlot(a_face, a_slot);
            return found && found->editorID == a_edid && found->source == "blank";
        };

        const auto khajiitMan = noBoth("khajiit", "male");
        Check(khajiitMan.raceIdentifier == kKhajiit, "Khajiit man: the race is Khajiit");
        Check(blankIs(khajiitMan, "scar", "MarksMaleKhajiitScar00"), "Khajiit man: no scars -> MarksMaleKhajiitScar00");
        Check(blankIs(khajiitMan, "facial_hair", "KhajiitNoBeard"), "Khajiit man: no beard -> KhajiitNoBeard");
        Check(khajiitMan.unresolved.empty(), "Khajiit man: no warning");
        Check(khajiitMan.removed == std::vector<std::string>({ "scar", "facial_hair" }),
            "Khajiit man: both slots removed");

        const auto khajiitWoman = noBoth("khajiit", "female");
        Check(blankIs(khajiitWoman, "scar", "MarksFemaleKhajiitScar00"),
            "Khajiit woman: no scars -> MarksFemaleKhajiitScar00 (her own, not the man's)");
        Check(!PartInSlot(khajiitWoman, "facial_hair"), "Khajiit woman: no beard part is invented");
        Check(!HasUnresolved(khajiitWoman, "parts.facial_hair"), "Khajiit woman: no beard warning");
        Check(hasNote(khajiitWoman, "parts.facial_hair: this race and sex has no facial_hair"),
            "Khajiit woman: an info note says there is no beard slot");

        const auto argonianMan = noBoth("argonian", "male");
        Check(blankIs(argonianMan, "scar", "MarksMaleArgonianScar00"), "Argonian man: no scars -> MarksMaleArgonianScar00");
        Check(!PartInSlot(argonianMan, "facial_hair"), "Argonian man: no beard part is invented");
        Check(argonianMan.unresolved.empty(), "Argonian man: no warning");
        Check(hasNote(argonianMan, "parts.facial_hair: this race and sex has no facial_hair"),
            "Argonian man: an info note says there is no beard slot");
        Check(argonianMan.removed == std::vector<std::string>({ "scar" }), "Argonian man: only the scar is removed");

        const auto argonianWoman = noBoth("argonian", "female");
        Check(blankIs(argonianWoman, "scar", "MarksFemaleArgonianScar00"),
            "Argonian woman: no scars -> MarksFemaleArgonianScar00");
        Check(!PartInSlot(argonianWoman, "facial_hair") && argonianWoman.unresolved.empty(),
            "Argonian woman: no beard part, no warning");
        Check(hasNote(argonianWoman, "parts.facial_hair: this race and sex has no facial_hair"),
            "Argonian woman: an info note says there is no beard slot");

        // Control: the Nord keeps the named blank over a meshless decoy.
        const auto nord = ResolveText(
            R"({"identity":{"race":"nord","sex":"male"},"parts":{"facial_hair":{"remove":true}}})", catalog);
        Check(blankIs(nord, "facial_hair", "HumanBeard00NoBeard"),
            "Nord man: no beard stays HumanBeard00NoBeard (named blank beats a lower meshless id)");

        // A slot whose race has parts but no blank of either kind still warns.
        auto noBlank = catalog;
        std::erase_if(noBlank.headParts, [](const HeadPartEntry& a_entry) { return a_entry.meshless; });
        const auto stuck = ResolveText(
            R"({"identity":{"race":"argonian","sex":"male"},"parts":{"scar":{"remove":true}}})", noBlank);
        Check(HasUnresolved(stuck, "parts.scar") && !PartInSlot(stuck, "scar"),
            "Argonian man, no blank installed: the scar slot warns, nothing invented");

        // K10n E4 (D128): a part ASKED for never gets the blank variant, even
        // where the blank has the lowest formIdentifier (Khajiit man: Scar00).
        const auto asked = [&](const Catalog& a_catalog, const char* a_race, const char* a_sex,
                               const char* a_slot, const char* a_word) {
            return ResolveText(std::string(R"({"identity":{"race":")") + a_race +
                                   R"(","sex":")" + a_sex + R"("},"parts":{")" + a_slot +
                                   R"(":{"keywords":[")" + a_word + R"("]}}})",
                a_catalog);
        };
        const auto keywordIs = [](const ResolvedFace& a_face, const char* a_slot, const char* a_edid) {
            const auto* found = PartInSlot(a_face, a_slot);
            return found && found->editorID == a_edid && found->source == "keyword-match";
        };
        const auto scarAsked = asked(catalog, "khajiit", "male", "scar", "scar");
        Check(keywordIs(scarAsked, "scar", "MarksMaleKhajiitScar01"),
            "Khajiit man, 'scar' asked: a scar with a mesh (Scar01), never Scar00");
        const auto* scarPart = PartInSlot(scarAsked, "scar");
        Check(scarPart && std::none_of(scarPart->candidates.begin(), scarPart->candidates.end(),
                              [](const auto& a_candidate) {
                                  return a_candidate.editorID == "MarksMaleKhajiitScar00";
                              }),
            "Khajiit man, 'scar' asked: Scar00 is not even a ranked candidate");
        const auto beardAsked = asked(catalog, "khajiit", "male", "facial_hair", "beard");
        Check(keywordIs(beardAsked, "facial_hair", "KhajiitBeard"),
            "Khajiit man, 'beard' asked: KhajiitBeard, never KhajiitNoBeard");
        const auto nordBeard = asked(catalog, "nord", "male", "facial_hair", "beard");
        Check(keywordIs(nordBeard, "facial_hair", "HumanBeardFull"),
            "Nord man, 'beard' asked: HumanBeardFull, not the named blank nor the meshless decoy");
        const auto womanScar = asked(catalog, "argonian", "female", "scar", "scar");
        Check(keywordIs(womanScar, "scar", "MarksFemaleArgonianScar02"),
            "Argonian woman, 'scar' asked: Scar02, never Scar00");

        // Only the blank serves: the slot says so and nothing is put in.
        auto onlyBlank = catalog;
        std::erase_if(onlyBlank.headParts, [](const HeadPartEntry& a_entry) {
            return a_entry.editorID == "MarksFemaleArgonianScar02";
        });
        const auto stuckScar = asked(onlyBlank, "argonian", "female", "scar", "scar");
        Check(!PartInSlot(stuckScar, "scar"), "only the blank serves: no part is put in the slot");
        Check(std::any_of(stuckScar.unresolved.begin(), stuckScar.unresolved.end(),
                  [](const auto& a_item) {
                      return a_item.attribute == "parts.scar" &&
                             a_item.reason.find("only the blank variant") != std::string::npos;
                  }),
            "only the blank serves: the unresolved line says so");

        // The removal sign still takes the blank (D126 unchanged).
        Check(blankIs(noBoth("khajiit", "male"), "scar", "MarksMaleKhajiitScar00"),
            "remove sign still gives Scar00");

        // K10q (D133): the show sign - "with a scar" / "with a beard" and no
        // style word. Any part that shows, never the blank, its own source.
        std::cout << "[3i2] show sign (K10q, D133)\n";
        const auto showOf = [&](const Catalog& a_catalog, const char* a_race, const char* a_sex,
                                const char* a_slot, const char* a_extra) {
            return ResolveText(std::string(R"({"identity":{"race":")") + a_race +
                                   R"(","sex":")" + a_sex + R"("},"parts":{")" + a_slot +
                                   R"(":{"show":true)" + a_extra + R"(}}})",
                a_catalog);
        };
        const auto shownIs = [](const ResolvedFace& a_face, const char* a_slot, const char* a_edid) {
            const auto* found = PartInSlot(a_face, a_slot);
            return found && found->editorID == a_edid && found->source == "asked-to-show";
        };
        const auto khajiitScar = showOf(catalog, "khajiit", "male", "scar", "");
        Check(shownIs(khajiitScar, "scar", "MarksMaleKhajiitScar01"),
            "Khajiit man, show scar: MarksMaleKhajiitScar01 (has a mesh), source asked-to-show");
        const auto* shownScar = PartInSlot(khajiitScar, "scar");
        Check(shownScar && shownScar->candidates.size() == 2 &&
                  shownScar->candidates[0].editorID == "MarksMaleKhajiitScar01" &&
                  shownScar->candidates[1].editorID == "MarksMaleKhajiitScars01",
            "Khajiit man, show scar: the list is Scar01, Scars01 - Scar00 left out");
        Check(khajiitScar.unresolved.empty(), "Khajiit man, show scar: no warning");
        Check(hasNote(khajiitScar, "parts.scar: asked to show one"),
            "Khajiit man, show scar: a note says why the part was chosen");
        const auto khajiitNext = showOf(catalog, "khajiit", "male", "scar", R"(,"pick":1)");
        Check(shownIs(khajiitNext, "scar", "MarksMaleKhajiitScars01") &&
                  PartInSlot(khajiitNext, "scar")->chosenIndex == 1,
            "Khajiit man, show scar, pick 1: the part changes to Scars01");
        const auto khajiitWrap = showOf(catalog, "khajiit", "male", "scar", R"(,"pick":2)");
        Check(shownIs(khajiitWrap, "scar", "MarksMaleKhajiitScar01"), "pick 2 wraps to the first");
        Check(shownIs(showOf(catalog, "khajiit", "male", "facial_hair", ""), "facial_hair", "KhajiitBeard"),
            "Khajiit man, show beard: KhajiitBeard, never KhajiitNoBeard");
        Check(shownIs(showOf(catalog, "nord", "male", "facial_hair", ""), "facial_hair", "HumanBeardFull"),
            "Nord man, show beard: HumanBeardFull, not the named blank nor the meshless decoy");
        {
            const auto argonianBeard = showOf(catalog, "argonian", "male", "facial_hair", "");
            Check(!PartInSlot(argonianBeard, "facial_hair") &&
                      HasUnresolved(argonianBeard, "parts.facial_hair"),
                "Argonian man, show beard: UNRESOLVED, no part invented");
        }
        {
            const auto onlyBlankShow = showOf(onlyBlank, "argonian", "female", "scar", "");
            Check(!PartInSlot(onlyBlankShow, "scar") &&
                      std::any_of(onlyBlankShow.unresolved.begin(), onlyBlankShow.unresolved.end(),
                          [](const auto& a_item) {
                              return a_item.attribute == "parts.scar" &&
                                     a_item.reason.find("only the blank variant") != std::string::npos;
                          }),
                "only the blank serves, show: the D128 UNRESOLVED line");
        }
        {
            const auto womanBeard = showOf(catalog, "khajiit", "female", "facial_hair", "");
            Check(!PartInSlot(womanBeard, "facial_hair") &&
                      std::any_of(womanBeard.unresolved.begin(), womanBeard.unresolved.end(),
                          [](const auto& a_item) {
                              return a_item.reason.find("not applicable to a female") != std::string::npos;
                          }),
                "Khajiit woman, show beard: the female rule that already exists");
        }
        // Keywords still decide when present; remove still wins over show.
        Check(keywordIs(ResolveText(R"({"identity":{"race":"khajiit","sex":"male"},)"
                                    R"("parts":{"scar":{"show":true,"keywords":["scars"]}}})", catalog),
                  "scar", "MarksMaleKhajiitScar01"),
            "show beside keywords: the keyword match (source keyword-match), as before");
        Check(blankIs(ResolveText(R"({"identity":{"race":"khajiit","sex":"male"},)"
                                  R"("parts":{"scar":{"show":true,"remove":true}}})", catalog),
                  "scar", "MarksMaleKhajiitScar00"),
            "show beside remove: remove, as before");
        {
            const auto onHair = ResolveText(
                R"({"identity":{"race":"nord","sex":"male"},"parts":{"brows":{"show":true}}})", catalog);
            Check(hasNote(onHair, "parts.brows: show is only for scar and facial_hair"),
                "show on another slot: ignored with a note, as remove");
        }

        // The dump loader: "model":"" is meshless, a path or no key is not.
        const auto dump = Json::parse(R"({"headParts":[
            {"formID":"000EE880","file":"Skyrim.esm","editorID":"MarksMaleKhajiitScar00","type":"Scars","playable":true,"male":true,"model":""},
            {"formID":"000EE881","file":"Skyrim.esm","editorID":"MarksMaleKhajiitScar01","type":"Scars","playable":true,"male":true,
             "model":"Actors\\Character\\Character Assets\\FaceParts\\MaleKhajiitScar01.nif"},
            {"formID":"000EE882","file":"Skyrim.esm","editorID":"OldDumpNoModelKey","type":"Scars","playable":true,"male":true}
        ]})");
        const auto loaded = Likeness::CatalogModel::LoadFromDumpJson(dump);
        const auto meshlessOf = [&](const char* a_edid) {
            const auto it = std::find_if(loaded.headParts.begin(), loaded.headParts.end(),
                [&](const HeadPartEntry& a_entry) { return a_entry.editorID == a_edid; });
            return it != loaded.headParts.end() && it->meshless;
        };
        Check(loaded.headParts.size() == 3, "dump: three parts loaded");
        Check(meshlessOf("MarksMaleKhajiitScar00"), "dump: empty model -> meshless");
        Check(!meshlessOf("MarksMaleKhajiitScar01"), "dump: a model path -> not meshless");
        Check(!meshlessOf("OldDumpNoModelKey"), "dump: no model key -> not meshless (unknown)");
    }

    // ---------------------------------------------------------------------
    // D022 / BACKLOG B1: extended sliders (morphs.custom).
    // ---------------------------------------------------------------------

    const Likeness::Resolver::ResolvedCustomMorph* CustomOf(
        const ResolvedFace& a_face, const std::string& a_slider)
    {
        const auto it = std::find_if(a_face.customMorphs.begin(),
            a_face.customMorphs.end(),
            [&](const auto& a_morph) { return a_morph.slider == a_slider; });
        return it != a_face.customMorphs.end() ? &*it : nullptr;
    }

    void TestSliderCatalogParse()
    {
        std::cout << "[6] slider catalog: ini parsing mirrors skee64\n";
        namespace Sliders = Likeness::SliderCatalog;

        const auto races = Sliders::ParseRacesIni(
            "# comment line\n"
            "\n"
            "NordRace   = sliders\\human.ini\n"
            "TestRace   = sliders\\a.ini, sliders\\b.ini\n"
            "ElderRace  = :shared\\common.ini\n"
            "garbage line without equals\n");
        Check(races.size() == 3, "races.ini: three race entries parsed");
        Check(races.count("NordRace") &&
                  races.at("NordRace") ==
                      std::vector<std::string>{ "sliders\\human.ini" },
            "races.ini: single path kept verbatim");
        Check(races.count("TestRace") && races.at("TestRace").size() == 2 &&
                  races.at("TestRace")[1] == "sliders\\b.ini",
            "races.ini: comma-separated multi-path split (skee ReadRaces:792)");
        Check(races.count("ElderRace") &&
                  races.at("ElderRace")[0] == ":shared\\common.ini",
            "races.ini: ':' root-relative prefix preserved for the caller");

        const auto sets = Sliders::ParseSlidersIni(
            "PreSection = 8, Slider, None, X\n"       // before any header: Male
            "[Male]\n"
            "CME_MouthWidth = 128, Slider, CME_MouthNarrow, CME_MouthWide\n"
            "CME_NoseType   = 16, Preset, ece_HumNoseType, 30\n"  // filtered
            "[SomethingElse]\n"                       // unknown: gender unchanged
            "StillMale = 8, Slider, None, Y\n"
            "[Female]\n"
            "CME_MouthWidth   = 128, Slider, CME_MouthNarrow, CME_MouthWide\n"
            "CME_MouthWidth   = 128, Slider, CME_MouthNarrow, CME_MouthWide\n"  // dupe
            "NSK_LipThickness = 128, Slider, NSK_LipThicknessLower, NSK_LipThicknessUpper\n"
            "# comment = 1, Slider, a, b\n");
        Check(sets.male == std::vector<std::string>{
                  "CME_MouthWidth", "PreSection", "StillMale" },
            "sliders ini: male set sorted; pre-section and unknown-section "
            "lines land in Male (skee gender default)");
        Check(sets.female == std::vector<std::string>{
                  "CME_MouthWidth", "NSK_LipThickness" },
            "sliders ini: female set deduplicated, Preset type filtered out");
    }

    // Real-modlist check (gate: "enumeracao conferida contra a modlist
    // real"): the fixtures are the actual racemenu.esp/races.ini and
    // sliders/human.ini extracted byte-for-byte from the installed
    // RaceMenu.bsa (BSA v105 parse + lz4, 2026-08-10). Requires cwd =
    // plugin-skse/, same rule as jslot_tests.
    void TestSliderCatalogRealFiles()
    {
        std::cout << "[6b] slider catalog: real RaceMenu.bsa ini fixtures\n";
        namespace Sliders = Likeness::SliderCatalog;

        const auto slurp = [](const char* a_path) -> std::string {
            std::ifstream stream(a_path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(stream),
                std::istreambuf_iterator<char>());
        };
        const auto racesText = slurp("tests/fixtures/racemenu_races.ini");
        const auto humanText = slurp("tests/fixtures/racemenu_human.ini");
        if (racesText.empty() || humanText.empty()) {
            std::cout << "SKIP: RaceMenu ini fixtures not present (they are not redistributed "
                         "here; see DEVELOPMENT.md)\n";
            return;
        }

        const auto races = Sliders::ParseRacesIni(racesText);
        Check(races.size() == 20, "real races.ini: 20 race entries (10 races + vampires)");
        Check(races.count("NordRace") &&
                  races.at("NordRace") ==
                      std::vector<std::string>{ "sliders\\human.ini" },
            "real races.ini: NordRace -> sliders\\human.ini");
        Check(races.count("KhajiitRace") &&
                  races.at("KhajiitRace") ==
                      std::vector<std::string>{ "sliders\\beast.ini" },
            "real races.ini: KhajiitRace -> sliders\\beast.ini");

        const auto sets = Sliders::ParseSlidersIni(humanText);
        Check(!sets.male.empty() && !sets.female.empty(),
            "real human.ini: both gender sets populated");
        const auto has = [](const std::vector<std::string>& a_list,
                             const char*                    a_name) {
            return std::binary_search(a_list.begin(), a_list.end(),
                std::string(a_name));
        };
        // The CME mouth cluster the extended descriptor table targets.
        Check(has(sets.female, "CME_MouthWidth") &&
                  has(sets.female, "CME_UpperLipHeight") &&
                  has(sets.female, "CME_LowerLipHeight") &&
                  has(sets.female, "CME_MouthUpDown"),
            "real human.ini female: CME mouth cluster present");
        Check(has(sets.male, "CME_MouthWidth"),
            "real human.ini male: CME_MouthWidth present");
        // Preset-type entries must NOT leak into the value-carrier set.
        Check(!has(sets.female, "CME_NoseType") && !has(sets.female, "CME_LipType"),
            "real human.ini: Preset-type entries filtered out");
        // EFM is NOT part of RaceMenu.bsa - it is a separate mod.
        Check(!has(sets.female, "EFM_Lip_Upper_Width"),
            "real human.ini: no EFM sliders (separate mod, absent here)");
    }

    void TestExtendedSlidersPresent()
    {
        std::cout << "[7] extended sliders installed: descriptors emit morphs.custom\n";
        auto catalog = RichCatalog();
        // sorted, as the runtime builder guarantees (HasExtendedSlider
        // binary-searches)
        catalog.races[0].female.extendedSliders = {
            "CME_LowerLipHeight", "CME_MouthUpDown", "CME_MouthWidth",
            "CME_UpperLipHeight"
        };

        const auto spec = Spec::Parse(Json::parse(R"({
            "spec": 1,
            "identity": { "race": "test", "sex": "female" },
            "shape": { "descriptors": {
                "mouth_width": 0.5, "lip_fullness": 0.4, "mouth_height": 0.2
            } }
        })"));
        const auto face = Resolve(spec, catalog);

        const auto* width = CustomOf(face, "CME_MouthWidth");
        Check(width && Near(width->value, Soft(0.4, 1.0)),
            "mouth_width 0.5 -> CME_MouthWidth soft(0.4)");
        const auto* upper = CustomOf(face, "CME_UpperLipHeight");
        const auto* lower = CustomOf(face, "CME_LowerLipHeight");
        Check(upper && Near(upper->value, Soft(0.2, 1.0)) && lower &&
                  Near(lower->value, Soft(0.2, 1.0)),
            "lip_fullness 0.4 -> CME upper/lower lip height soft(0.2) each");
        const auto* upDown = CustomOf(face, "CME_MouthUpDown");
        Check(upDown && Near(upDown->value, Soft(0.1, 1.0)),
            "mouth_height 0.2 -> CME_MouthUpDown soft(0.1)");
        Check(CustomOf(face, "EFM_Lip_Upper_Width") == nullptr &&
                  CustomOf(face, "EFM_Lip_Upper_Thickness") == nullptr,
            "EFM sliders not installed are NEVER emitted");
        Check(face.morphs[13] == 0.4f && face.morphs[12] == 0.2f,
            "vanilla morph contributions still applied alongside");
        Check(!HasUnresolved(face, "shape.descriptors.mouth_width"),
            "mouth_width resolves when an extended slider is present");

        // bridge: custom morphs reach the writer and the attested JSON shape
        const auto choices = Likeness::Resolver::ToWriterChoices(face);
        Check(choices.customMorphs.size() == face.customMorphs.size(),
            "custom morphs carried into WriterChoices");
        const auto tree = BuildPreset(choices).Serialize();
        const auto& custom = tree["morphs"]["custom"];
        Check(custom.is_array() && custom.size() == 4,
            "writer emits morphs.custom as an array");
        bool shapeOk = !custom.empty();
        for (const auto& entry : custom) {
            shapeOk = shapeOk && entry.size() == 2 && entry.contains("name") &&
                      entry.contains("value");
        }
        Check(shapeOk, "morphs.custom entries have exactly the attested "
                       "{name, value} shape (Nord Female 6-6.jslot)");
        Check(Likeness::Jslot::Preset::Parse(tree).Serialize() == tree,
            "preset with morphs.custom round-trips through the jslot model");
    }

    void TestTriFilterInResolver()
    {
        std::cout << "[7b] .tri filter: a slider that moves nothing is dropped\n";
        auto catalog = RichCatalog();
        catalog.races[0].female.extendedSliders = {
            "CME_MouthUpDown", "CME_MouthWidth"
        };
        catalog.races[0].female.sliderMorphs = {
            { "CME_MouthWidth", { "CME_Mouth_Narrow", "CME_Mouth_Wide" } },
            { "CME_MouthUpDown", { "CME_Mouth_Down", "CME_Mouth_Up" } },
        };
        for (auto& part : catalog.headParts) {
            if (part.formIdentifier == "Test.esm|000101") {
                part.chargenTri = "actors\\character\\facetest\\femaleheadchargen.tri";
            }
        }
        using Likeness::MorphTargets::TriSummary;
        Likeness::MorphTargets::Host host;
        host.self = TriSummary{ 100, {} };
        host.extensions.push_back({ "fit.tri", TriSummary{ 100, { "cme_mouth_up", "cme_mouth_down" } } });
        host.extensions.push_back({ "wrong.tri", TriSummary{ 60, { "cme_mouth_wide", "cme_mouth_narrow" } } });
        catalog.morphIndex.hosts["actors\\character\\facetest\\femaleheadchargen.tri"] = host;

        const auto spec = Spec::Parse(Json::parse(R"({
            "spec": 1,
            "identity": { "race": "test", "sex": "female" },
            "shape": { "descriptors": { "mouth_width": 0.5, "mouth_height": 0.2 } }
        })"));
        const auto face = Resolve(spec, catalog);
        Check(CustomOf(face, "CME_MouthWidth") == nullptr,
            "slider whose only extension has 60 vertices on a 100-vertex head is dropped");
        Check(CustomOf(face, "CME_MouthUpDown") != nullptr,
            "slider whose extension fits is kept");
        const bool noted = std::any_of(face.notes.begin(), face.notes.end(),
            [](const std::string& a_note) {
                return a_note.find("CME_MouthWidth dropped") != std::string::npos &&
                       a_note.find("60") != std::string::npos &&
                       a_note.find("100") != std::string::npos;
            });
        Check(noted, "the drop is noted with slider name and both counts");

        // no index (older dump, or the builder could not read): nothing changes
        catalog.morphIndex.hosts.clear();
        Check(CustomOf(Resolve(spec, catalog), "CME_MouthWidth") != nullptr,
            "without .tri data the slider is kept");
    }

    void TestExtendedSlidersAbsent()
    {
        std::cout << "[8] extended sliders missing: honest fallback\n";
        const auto catalog = RichCatalog();  // no extendedSliders at all

        const auto spec = Spec::Parse(Json::parse(R"({
            "spec": 1,
            "identity": { "race": "test", "sex": "female" },
            "shape": { "descriptors": {
                "mouth_width": 0.5, "lip_fullness": 0.4, "made_up_thing": 1.0
            } }
        })"));
        const auto face = Resolve(spec, catalog);

        Check(face.customMorphs.empty(), "no custom morphs without installed sliders");
        Check(HasUnresolved(face, "shape.descriptors.mouth_width"),
            "extended-only descriptor becomes unresolved when sliders are absent");
        Check(HasUnresolved(face, "shape.descriptors.made_up_thing"),
            "unknown descriptor still unresolved");
        Check(face.morphs[13] == 0.4f,
            "lip_fullness still lands on the vanilla morph");
        const bool noted = std::any_of(face.notes.begin(), face.notes.end(),
            [](const std::string& a_note) {
                return a_note.find("lip_fullness") != std::string::npos &&
                       a_note.find("not installed") != std::string::npos;
            });
        Check(noted, "vanilla+extended descriptor degrades with a note");

        // conservative clamp: |value * scale| capped by the table limit
        auto efmCatalog = RichCatalog();
        efmCatalog.races[0].female.extendedSliders = { "EFM_Lip_Upper_Width" };
        const auto efmSpec = Spec::Parse(Json::parse(R"({
            "spec": 1,
            "identity": { "race": "test", "sex": "female" },
            "shape": { "descriptors": { "mouth_width": 1.0 } }
        })"));
        const auto efmFace = Resolve(efmSpec, efmCatalog);
        const auto* efm = CustomOf(efmFace, "EFM_Lip_Upper_Width");
        Check(efm && Near(efm->value, Soft(2.0, 3.0)) && efm->value < 3.0,
            "EFM contribution scaled (1.0 * 2.0), soft-saturated under its limit of 3.0");
        Check(CustomOf(efmFace, "CME_MouthWidth") == nullptr,
            "CME slider not in this catalog stays unemitted");
    }

    void TestCorpusDescriptorExpansion()
    {
        std::cout << "[9] D047 corpus-backed descriptor expansion\n";
        auto catalog = RichCatalog();
        // sorted, as the runtime builder guarantees (HasExtendedSlider
        // binary-searches)
        catalog.races[0].female.extendedSliders = {
            "CME_EyesSize",
            "EFM_Cheek_Depth",
            "EFM_Cheek_Height",
            "EFM_Eyes_Lower_Shape",
            "EFM_Eyes_Upper_Shape",
            "EFM_Nose_Tip_Width",
            "EFM_Nose_Width",
            "NSK_NoseWidth",
        };

        const auto spec = Spec::Parse(Json::parse(R"({
            "spec": 1,
            "identity": { "race": "test", "sex": "female" },
            "shape": { "descriptors": {
                "nose_width": 0.5, "eye_shape": 0.5, "eye_size": 0.5,
                "cheekbone_height": 0.5, "cheek_hollow": 0.5
            } }
        })"));
        const auto face = Resolve(spec, catalog);

        // extended-only descriptor, several sliders at once
        const auto* noseWidth = CustomOf(face, "EFM_Nose_Width");
        const auto* noseTip   = CustomOf(face, "EFM_Nose_Tip_Width");
        const auto* noseNsk   = CustomOf(face, "NSK_NoseWidth");
        Check(noseWidth && Near(noseWidth->value, Soft(0.5, 1.5)),
            "nose_width 0.5 -> EFM_Nose_Width soft(0.5) (B5 unblocked)");
        Check(noseTip && Near(noseTip->value, Soft(0.6, 2.2)) && noseNsk &&
                  Near(noseNsk->value, Soft(0.2, 0.6)),
            "nose_width fans out to tip/NSK sliders with corpus scales");
        Check(CustomOf(face, "EFM_Nose_Wing_Width") == nullptr,
            "wing slider absent from this catalog stays unemitted");

        // negative scale: +eye_shape (almond) pushes the EFM shape DOWN
        const auto* upperShape = CustomOf(face, "EFM_Eyes_Upper_Shape");
        Check(upperShape && Near(upperShape->value, -Soft(1.0, 3.0)),
            "eye_shape 0.5 -> EFM_Eyes_Upper_Shape soft(-1.0) (corpus direction)");

        // enriched vanilla descriptor: keeps morph AND gains the slider
        const auto* cheekHeight = CustomOf(face, "EFM_Cheek_Height");
        Check(face.morphs[5] == 0.5f && cheekHeight &&
                  Near(cheekHeight->value, Soft(0.5, 1.5)),
            "cheekbone_height keeps vanilla morph and gains EFM_Cheek_Height");

        // cheek_hollow drives Cheek_Depth negative (sunken)
        const auto* cheekDepth = CustomOf(face, "EFM_Cheek_Depth");
        Check(cheekDepth && Near(cheekDepth->value, -Soft(0.5, 1.5)),
            "cheek_hollow 0.5 -> EFM_Cheek_Depth soft(-0.5)");

        Check(!HasUnresolved(face, "shape.descriptors.eye_size"),
            "eye_size resolves when at least one slider is present");

        // no sliders installed: extended-only descriptors degrade honestly
        const auto bare = Resolve(spec, RichCatalog());
        Check(HasUnresolved(bare, "shape.descriptors.nose_width") &&
                  HasUnresolved(bare, "shape.descriptors.eye_shape") &&
                  HasUnresolved(bare, "shape.descriptors.eyelid_droop") == false,
            "extended-only descriptors unresolved without sliders "
            "(eyelid_droop untouched by this spec)");
        Check(bare.customMorphs.empty(),
            "no custom morphs emitted without installed sliders");
        Check(bare.morphs[5] == 0.5f,
            "cheekbone_height still lands on the vanilla morph");
    }

    // L1 item 3: extreme descriptors must not all pin to the same limit.
    void TestSoftSaturation()
    {
        std::cout << "[9b] soft saturation instead of the hard p10/p90 cut\n";
        auto catalog = RichCatalog();
        catalog.races[0].female.extendedSliders = { "EFM_Cheek_Depth" };

        // EFM_Cheek_Depth (limit 1.5) is fed by cheekbone_prominence (+1.0 *
        // v) and cheek_hollow (-1.0 * v): v and -v add up to 2v. Descriptor
        // values parse into [-1, 1], so the three pairs below accumulate to
        // raw 2.0, 1.8 and 1.6, all beyond the limit: the old hard clamp
        // returned exactly 1.5 for every one of them.
        std::vector<double> values;
        for (const char* v : { "1.0", "0.9", "0.8" }) {
            const std::string s = v;
            const auto spec = Spec::Parse(Json::parse(std::string(R"({
                "spec": 1,
                "identity": { "race": "test", "sex": "female" },
                "shape": { "descriptors": { "cheekbone_prominence": )") +
                s + R"(, "cheek_hollow": -)" + s + " } }}"));
            const auto face = Resolve(spec, catalog);
            const auto* depth = CustomOf(face, "EFM_Cheek_Depth");
            values.push_back(depth ? depth->value : -1.0);
        }
        Check(values[0] > values[1] && values[1] > values[2] && values[0] < 1.5,
            "extreme descriptors stay strictly ordered and under the limit");
        Check(!Near(values[0], values[1]) && !Near(values[1], values[2]),
            "three extreme descriptors do not all land on the same limit");
        Check(Near(values[0], Soft(2.0, 1.5)) && Near(values[2], Soft(1.6, 1.5)),
            "value follows limit * tanh(x / limit)");
    }

    // ---------------------------------------------------------------------
    // B2 - YPS hair bank (runtime-read variant). Fake bank labeling the
    // RichCatalog hairs: ShortBob is chin-ish (6st), LongStraight is
    // bra-strap straight AND doubles as a ponytail (10st/10po), LongWavy is
    // hip length permed (13pe).
    // ---------------------------------------------------------------------
    Likeness::HairBank::Bank FakeBank()
    {
        Likeness::HairBank::Bank bank;
        const auto doc = Json::parse(R"({
            "stringList": {
                "6st": [ "HairFemaleShortBob" ],
                "10st": [ "HairFemaleLongStraight" ],
                "10po": [ "HairFemaleLongStraight" ],
                "13pe": [ "HairFemaleLongWavy" ],
                "versionstring": [ "not a stage key" ],
                "99st": [ "stage out of range" ]
            }
        })");
        Likeness::HairBank::AddBankJson(bank, "Test.esm", doc);
        return bank;
    }

    void TestHairBankModel()
    {
        std::cout << "[5a] hair bank: parsing and prefix lookup\n";
        const auto bank = FakeBank();
        Check(bank.Loaded() && bank.fileCount == 1, "fake bank loads one file");
        Check(bank.EntryCount() == 4, "bad keys skipped, 4 entries kept");

        const auto straight = Likeness::HairBank::Lookup(bank,
            "Test.esm|000202", "HairFemaleLongStraight");
        Check(straight && straight->stages == std::set<int>{ 10 } &&
                  straight->categories == std::set<std::string>{ "po", "st" },
            "lookup merges every category of the same style");

        const auto cased = Likeness::HairBank::Lookup(bank,
            "TEST.ESM|000210", "HAIRFEMALESHORTBOB");
        Check(cased && cased->stages.contains(6), "lookup is case-insensitive");

        const auto prefixed = Likeness::HairBank::Lookup(bank,
            "Test.esm|000999", "HairFemaleShortBobV2");
        Check(prefixed && prefixed->stages.contains(6),
            "bank values match as editorID prefixes");

        Check(!Likeness::HairBank::Lookup(bank, "Other.esp|000001",
                  "HairFemaleShortBob").has_value(),
            "unknown plugin yields no label");

        // Longest matching prefix wins: 0TitaniumPB (13st) must not inherit
        // 0Titanium (11br).
        Likeness::HairBank::Bank ks;
        Likeness::HairBank::AddBankJson(ks, "KS.esp", Json::parse(R"({
            "stringList": { "11br": ["0Titanium"], "13st": ["0TitaniumPB"] }
        })"));
        const auto pb = Likeness::HairBank::Lookup(ks, "KS.esp|1", "0TitaniumPB");
        Check(pb && pb->stages == std::set<int>{ 13 },
            "longest prefix wins (0TitaniumPB is 13, not 11)");
        const auto ti = Likeness::HairBank::Lookup(ks, "KS.esp|2", "0TitaniumX");
        Check(ti && ti->stages == std::set<int>{ 11 },
            "shorter prefix still serves its own styles");
    }

    void TestHairBankRequest()
    {
        std::cout << "[5b] hair bank: phrase extraction from keywords\n";
        using Likeness::HairBank::ExtractRequest;
        std::vector<std::string> notes;

        std::vector<std::string> kw{ "shoulder length" };
        auto request = ExtractRequest(kw, notes);
        Check(request.minStage == 8 && request.maxStage == 8 && kw.empty(),
            "'shoulder length' -> stages 8-8, keyword consumed");

        kw = { "shoulder", "length" };
        request = ExtractRequest(kw, notes);
        Check(request.minStage == 8 && request.maxStage == 8 && kw.empty(),
            "phrase split across two keywords still recognized");

        kw = { "very long", "wavy" };
        request = ExtractRequest(kw, notes);
        Check(request.minStage == 12 && request.maxStage == 15 &&
                  kw == std::vector<std::string>{ "wavy" },
            "'very long' -> 12-15; unrelated keyword kept");

        kw = { "very", "long" };
        request = ExtractRequest(kw, notes);
        Check(request.minStage == 12 && request.maxStage == 15,
            "'very'+'long' matches the two-word phrase, not bare 'long'");

        kw = { "long" };
        request = ExtractRequest(kw, notes);
        Check(request.minStage == 10 && request.maxStage == 21,
            "'long' alone -> 10-21");

        kw = { "mohawk" };
        request = ExtractRequest(kw, notes);
        Check(!request.HasLength() &&
                  request.categories ==
                      std::set<std::string>{ "bm", "nm" },
            "'mohawk' -> broad+narrow mohawk categories, no length");

        kw = { "waist length", "short" };
        notes.clear();
        request = ExtractRequest(kw, notes);
        Check(request.minStage == 12 && request.maxStage == 12 &&
                  !notes.empty() &&
                  notes.front().find("conflicts") != std::string::npos,
            "conflicting length phrases keep the first and note it");

        kw = { "wavy", "red" };
        request = ExtractRequest(kw, notes);
        Check(!request.Active() && kw.size() == 2,
            "no phrase -> inactive request, keywords untouched");
    }

    void TestHairBankResolve()
    {
        std::cout << "[5c] hair bank: resolver filter and fallback\n";
        const auto catalog = RichCatalog();
        const auto bank    = FakeBank();

        const auto resolveHair = [&](const Json& a_keywords,
                                     const Likeness::HairBank::Bank* a_bank) {
            auto spec = DemoSpec();
            spec["parts"]["hair"]["keywords"] = a_keywords;
            return Resolve(Spec::Parse(spec), catalog, a_bank);
        };
        const auto hasNote = [](const ResolvedFace& a_face, const char* a_needle) {
            return std::any_of(a_face.notes.begin(), a_face.notes.end(),
                [&](const std::string& a_note) {
                    return a_note.find(a_needle) != std::string::npos;
                });
        };

        auto face = resolveHair(Json::array({ "very long" }), &bank);
        auto* hair = PartInSlot(face, "hair");
        Check(hair && hair->editorID == "HairFemaleLongWavy" &&
                  hair->source == "keyword-match",
            "'very long' (12-15) picks the stage-13 style via the bank");
        Check(hasNote(face, "hair length filter") && hasNote(face, "YPS 1"),
            "bank filter action is reported in notes");

        face = resolveHair(Json::array({ "short" }), &bank);
        hair = PartInSlot(face, "hair");
        Check(hair && hair->editorID == "HairFemaleShortBob",
            "'short' (4-6) picks the stage-6 style");

        face = resolveHair(Json::array({ "ponytail" }), &bank);
        hair = PartInSlot(face, "hair");
        Check(hair && hair->editorID == "HairFemaleLongStraight",
            "'ponytail' picks the po-labeled style");

        face = resolveHair(Json::array({ "long", "straight" }), &bank);
        hair = PartInSlot(face, "hair");
        Check(hair && hair->editorID == "HairFemaleLongStraight",
            "length + style category combine (10-21 AND st)");

        // No coverage: nothing is labeled stage 17 - the constraint is
        // dropped, name matching gets the original keywords, and the
        // mandatory slot falls back to the race default.
        face = resolveHair(Json::array({ "knee length" }), &bank);
        hair = PartInSlot(face, "hair");
        Check(hair && hair->source == "race-default",
            "'knee length' uncovered -> race default fallback");
        Check(hasNote(face, "covers no installed style"),
            "uncovered request is reported in notes");

        // Empty bank pointer = feature off, no bank notes.
        const Likeness::HairBank::Bank empty;
        face = resolveHair(Json::array({ "very long" }), &empty);
        Check(!hasNote(face, "hair bank"),
            "empty bank leaves the pre-B2 behavior untouched");
    }

    void TestHairBankPhrasesAndFixtures()
    {
        std::cout << "[5d] hair bank: servable phrases + disk fixtures\n";
        const auto catalog = RichCatalog();
        const auto bank    = FakeBank();

        const auto phrases = Likeness::HairBank::ServablePhrases(bank, catalog);
        Check(phrases.contains("short") && phrases.contains("very long") &&
                  phrases.contains("long") && phrases.contains("hip length") &&
                  phrases.contains("bra strap length"),
            "length phrases with covered stages are advertised");
        Check(!phrases.contains("shoulder length") &&
                  !phrases.contains("waist length"),
            "length phrases without coverage are not advertised");
        Check(phrases.contains("curly") && phrases.contains("ponytail") &&
                  phrases.contains("straight") && !phrases.contains("mohawk"),
            "style phrases follow the covered categories");
        Check(Likeness::HairBank::ServablePhrases({}, catalog).empty(),
            "no bank -> no phrases advertised");

        // Disk fixtures (relative path - run from plugin-skse/, same rule
        // as jslot_tests).
        const auto disk =
            Likeness::HairBank::LoadFromDirectory("tests/fixtures/hairbank");
        if (!disk.Loaded()) {
            std::cout << "  SKIP  fixture dir not found - run from plugin-skse/\n";
            return;
        }
        Check(disk.fileCount == 2,
            "loads the two valid banks (broken/no-stage/non-plugin skipped)");
        Check(disk.EntryCount() == 11, "11 entries across both fixture banks");
        Check(std::any_of(disk.loadLog.begin(), disk.loadLog.end(),
                  [](const std::string& a_line) {
                      return a_line.find("not valid JSON") != std::string::npos;
                  }),
            "malformed bank is skipped and reported, never fatal");

        const auto trimmed = Likeness::HairBank::Lookup(disk,
            "FakeHair.esp|000001", "0AuraXL");
        Check(trimmed && trimmed->stages.contains(8),
            "whitespace-padded bank value is trimmed and prefix-matches");
        const auto vanilla = Likeness::HairBank::Lookup(disk,
            "Vanilla.esm|000002", "HairFemaleNord04");
        Check(vanilla && vanilla->stages.contains(8),
            "esm bank file loads under its plugin name");
        const auto pb = Likeness::HairBank::Lookup(disk,
            "FakeHair.esp|000003", "0TitaniumPB");
        Check(pb && pb->stages == std::set<int>{ 13 },
            "trailing-comment fixture parses; longest prefix wins on disk data");
    }

    // K10h (D109, D110, D112): the cases of the Lifecast round. A Nord-like
    // race whose female Complexion list is the vanilla one, in the vanilla
    // order, with the detail maps measured on the DEV load order.
    Catalog K10hCatalog()
    {
        Catalog out;
        const auto part = [](const char* a_id, const char* a_edid, PartType a_type) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.female         = true;
            entry.male           = false;
            return entry;
        };
        out.headParts = {
            part("Skyrim.esm|0E0001", "FemaleHeadNord", PartType::kFace),
            part("Skyrim.esm|0E0002", "HairFemaleNord01", PartType::kHair),
            // Blind variant sorts BEFORE the two-eyed one: the round's bug.
            part("Skyrim.esm|0E0003", "FemaleEyesHumanDarkBlueBlindRight", PartType::kEyes),
            part("Skyrim.esm|0E0004", "FemaleEyesHumanDarkBlue", PartType::kEyes),
            part("Skyrim.esm|0E0005", "FemaleEyesHumanBrown", PartType::kEyes),
            part("Skyrim.esm|0E0006", "FemaleBrowsHuman01", PartType::kEyebrows),
        };
        out.colors = {
            { "Skyrim.esm|0A042C", "Dark Blond", 0x383B2C, true },
            { "Skyrim.esm|0A042D", "Blond", 0x8A7A55, true },
            { "Skyrim.esm|0A042E", "Bright Blond", 0x514D39, true },
        };
        RaceEntry nord;
        nord.formIdentifier = "Skyrim.esm|013746";
        nord.editorID       = "NordRace";
        nord.name           = "Nord";
        nord.playable       = true;
        nord.female.defaultHeadPartIds = { "Skyrim.esm|0E0001", "Skyrim.esm|0E0002",
            "Skyrim.esm|0E0005", "Skyrim.esm|0E0006" };
        nord.female.hairColorIds = { "Skyrim.esm|0A042C", "Skyrim.esm|0A042D",
            "Skyrim.esm|0A042E" };
        nord.female.faceTextures = {
            { "Skyrim.esm|03B522", "Actors\\Character\\Male\\BlankDetailmap.dds" },
            { "Skyrim.esm|0645DB", "Actors\\Character\\Female\\FemaleHeadDetail_Age50.dds" },
            { "Skyrim.esm|0EAFA3", "Actors\\Character\\Female\\FemaleHeadDetail_Age40.dds" },
            { "Skyrim.esm|0EAFA4", "Actors\\Character\\Female\\FemaleHeadDetail_Rough.dds" },
            { "Skyrim.esm|0EAFA5", "Actors\\Character\\Female\\FemaleHeadDetail_Frekles.dds" },
        };
        out.races.push_back(std::move(nord));

        // A race whose list lacks the "many wrinkles" entry: the vanilla male
        // Dunmer, whose _Age50 set points at the Age40 detail map.
        RaceEntry dunmer;
        dunmer.formIdentifier = "Skyrim.esm|013742";
        dunmer.editorID       = "DarkElfRace";
        dunmer.name           = "Dark Elf";
        dunmer.playable       = true;
        dunmer.female.faceTextures = {
            { "Skyrim.esm|019390", "Actors\\Character\\Male\\BlankDetailmap.dds" },
            { "Skyrim.esm|0F2050", "Actors\\Character\\Male\\MaleHeadDetail_Age40.dds" },
        };
        out.races.push_back(std::move(dunmer));
        return out;
    }

    ResolvedFace ResolveText(const std::string& a_json, const Catalog& a_catalog)
    {
        return Resolve(Spec::Parse(Json::parse(a_json)), a_catalog, nullptr);
    }

    // ---------------------------------------------------------------------
    // K10j (D115-D117): hair length without the YPS bank.
    // ---------------------------------------------------------------------
    Catalog K10jCatalog()
    {
        Catalog out;
        const auto hair = [](const char* a_id, const char* a_edid, const char* a_race) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = PartType::kHair;
            entry.playable       = true;
            entry.female         = true;
            entry.male           = false;
            entry.validRaceIds   = { a_race };
            return entry;
        };
        const auto other = [](const char* a_id, const char* a_edid, PartType a_type) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.female         = true;
            return entry;
        };
        constexpr auto nord = "Skyrim.esm|013746";
        constexpr auto argo = "Skyrim.esm|013740";
        // Real editor IDs of the shipped table (data/packs/hair-length.json),
        // fake form IDs: the table is keyed by plugin + editor ID.
        out.headParts = {
            hair("KS Hairdo's.esp|00A001", "0Angelina", nord),         // short (the round)
            hair("KS Hairdo's.esp|00A002", "0Hourglass", nord),        // long, zmin 84.583
            hair("KS Hairdo's.esp|00A003", "0Bliss", nord),            // very long, 81.122
            hair("KS Hairdo's.esp|00A004", "0CrazyLove", nord),        // shoulder
            hair("Skyrim.esm|000010", "HairFemaleRedguard03", nord),   // shaved
            hair("Skyrim.esm|000011", "HairFemaleNord20", nord),       // chin
            hair("Mod.esp|000020", "HairFemaleLongMystery", nord),     // not measured, name: long
            hair("Mod.esp|000021", "HairFemaleMystery", nord),         // no length data
            hair("Skyrim.esm|000030", "ArgonianFemaleHornsTest", argo),
            other("Skyrim.esm|000101", "FemaleHeadNord", PartType::kFace),
            other("Skyrim.esm|000301", "FemaleEyesHumanBlue", PartType::kEyes),
            other("Skyrim.esm|000401", "FemaleBrowsHuman", PartType::kEyebrows),
            other("Skyrim.esm|000501", "MarksFemaleHumanoid00NoGash", PartType::kScar),
            other("Skyrim.esm|000502", "MarksFemaleHumanoidLeftGash", PartType::kScar),
        };
        out.colors = {
            { "Skyrim.esm|000701", "Blond", 0x8E7B4D, true },
            { "Skyrim.esm|000702", "Dark Blond", 0x383B2C, true },
            { "Skyrim.esm|000703", "Black", 0x101212, true },
        };
        const auto race = [&](const char* a_id, const char* a_edid, const char* a_name,
                              const char* a_defaultHair) {
            RaceEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_name;
            entry.playable       = true;
            entry.female.defaultHeadPartIds = { "Skyrim.esm|000101", "Skyrim.esm|000301",
                a_defaultHair, "Skyrim.esm|000401" };
            entry.female.hairColorIds = { "Skyrim.esm|000701", "Skyrim.esm|000702",
                "Skyrim.esm|000703" };
            entry.female.tints = { { 24, "SkinTone", "Tint/SkinTone.dds", 0xDDDDDD } };
            return entry;
        };
        out.races.push_back(race(nord, "NordRace", "Nord", "KS Hairdo's.esp|00A001"));
        out.races.push_back(race(argo, "ArgonianRace", "Argonian", "Skyrim.esm|000030"));
        return out;
    }

    void TestK10jHairLength()
    {
        using namespace Likeness::HairLength;
        std::cout << "[5e] K10j hair length: classes, table, precedence, filter, the round\n";

        // --- cuts (D113): each boundary belongs to the longer-side class above it
        Check(Classify(kChinZ, 2.0) == Class::kShort && Classify(kChinZ, 1.49) == Class::kShaved &&
                  Classify(kChinZ, std::nullopt) == Class::kShort,
            "at the chin: short, shaved only with a shell thinner than 1.5");
        Check(Classify(kChinZ - 0.001, std::nullopt) == Class::kChin &&
                  Classify(kClavicleZ, std::nullopt) == Class::kChin &&
                  Classify(kClavicleZ - 0.001, std::nullopt) == Class::kShoulder,
            "chin length runs from the chin down to the clavicle bone");
        Check(Classify(kShoulderZ, std::nullopt) == Class::kShoulder &&
                  Classify(kShoulderZ - 0.001, std::nullopt) == Class::kLong &&
                  Classify(kSpine1Z, std::nullopt) == Class::kLong &&
                  Classify(kSpine1Z - 0.001, std::nullopt) == Class::kVeryLong,
            "shoulder to midway clavicle-spine2, long to spine1, very long below");
        Check(Classify(115.585, std::nullopt) == Class::kShort,
            "0Angelina (zmin 115.585, the round) measures short");

        // --- phrases -> classes
        Check(ClassesForStages(10, 21) == std::set<Class>{ Class::kLong, Class::kVeryLong },
            "'long' (10-21) wants long or very long");
        Check(ClassesForStages(12, 15) == std::set<Class>{ Class::kVeryLong },
            "'very long' (12-15) wants very long");
        Check(ClassesForStages(4, 6) == std::set<Class>{ Class::kShort, Class::kChin },
            "'short' (4-6) wants short or chin length");
        Check(ClassesForStages(8, 8) == std::set<Class>{ Class::kShoulder } &&
                  ClassesForStages(1, 1) == std::set<Class>{ Class::kShaved },
            "'shoulder length' and 'bald' map to one class each");

        // --- name source
        Check(ClassesOfName("HairFemaleLongMystery", "") ==
                      std::set<Class>{ Class::kLong, Class::kVeryLong } &&
                  ClassesOfName("0ShortCut", "") == std::set<Class>{ Class::kShort, Class::kChin } &&
                  ClassesOfName("HairMaleBald", "") == std::set<Class>{ Class::kShaved },
            "name tokens long / short / bald");
        Check(ClassesOfName("HairLongShort", "").empty() && ClassesOfName("0Belong", "").empty() &&
                  ClassesOfName("HairFemaleNord04", "").empty(),
            "contradictory, partial-word or absent tokens say nothing");

        // --- the shipped table
        Likeness::Packs::PackSet table;
        {
            std::ifstream stream("../data/packs/hair-length.json", std::ios::binary);
            const auto document = Json::parse(stream, nullptr, false);
            Check(!document.is_discarded() &&
                      Likeness::Packs::AddPackJson(table, "hair-length.json", document),
                "data/packs/hair-length.json is a valid pack");
        }
        Check(table.HairLengthCount() == 1308, "the table measures 1308 hairs");
        std::map<Class, int> counts;
        for (const auto& pack : table.packs) {
            for (const auto& [key, row] : pack.hairLength) {
                ++counts[Classify(row.zmin, row.thickness)];
            }
        }
        Check(counts[Class::kShaved] == 3 && counts[Class::kShort] == 97 &&
                  counts[Class::kChin] == 194 && counts[Class::kShoulder] == 194 &&
                  counts[Class::kLong] == 662 && counts[Class::kVeryLong] == 158,
            "the code's cuts reproduce the D113 class counts over the whole table");
        const auto* angelina = table.FindHairLength("ks HAIRDO'S.esp", "0ANGELINA");
        Check(angelina && std::fabs(angelina->zmin - 115.585) < 1e-9,
            "lookup is by plugin + editor ID, case-insensitive");

        // The table pack is not a descriptor pack.
        const auto catalog = K10jCatalog();
        const auto all = Likeness::Packs::LoadFromPath("../data/packs");
        const auto active = Likeness::Packs::Activate(all, catalog, catalog.races[0].female, true);
        Check(std::find(active.packNames.begin(), active.packNames.end(), "hair-length") ==
                  active.packNames.end(),
            "Activate never lists the hair length pack");

        // --- precedence YPS > table > name
        Likeness::HairBank::Bank bank;
        Likeness::HairBank::AddBankJson(bank, "KS Hairdo's.esp",
            Json::parse(R"({ "stringList": { "6st": [ "0Hourglass" ] } })"));
        const auto& hourglass = catalog.headParts[1];
        Check(MeasureOf(&bank, &all, hourglass).source == Source::kYps &&
                  MeasureOf(nullptr, &all, hourglass).source == Source::kTable &&
                  MeasureOf(nullptr, nullptr, hourglass).source == Source::kNone,
            "the bank label wins over the table; no table, no name token: nothing");
        Check(MeasureOf(&bank, &all, catalog.headParts[6]).source == Source::kName &&
                  MeasureOf(&bank, &all, catalog.headParts[7]).source == Source::kNone,
            "a hair neither knows falls to its name, then to nothing");

        // --- the resolver filter
        const auto resolveHair = [&](const char* a_race, const Json& a_keywords,
                                     const Likeness::HairBank::Bank* a_bank,
                                     const Likeness::Packs::PackSet* a_packs) {
            auto spec = Json::parse(R"({ "spec": 1, "identity": { "sex": "female" } })");
            spec["identity"]["race"] = a_race;
            spec["parts"]["hair"]["keywords"] = a_keywords;
            return Resolve(Spec::Parse(spec), catalog, a_bank, a_packs);
        };
        const auto hairOf = [](const ResolvedFace& a_face) {
            const auto* part = PartInSlot(a_face, "hair");
            return part ? part->editorID : std::string("(none)");
        };
        auto face = resolveHair("nord", Json::array({ "long" }), nullptr, &all);
        const auto* hairPart = PartInSlot(face, "hair");
        Check(hairOf(face) == "0Hourglass" && hairPart->source == "keyword-match" &&
                  !hairPart->candidates.empty() &&
                  hairPart->candidates.front().length.find("long (table") == 0,
            "'long' picks a hair the table measures long, and says so");
        Check(!HasUnresolved(face, "parts.hair"), "'long' served: no unresolved line");
        face = resolveHair("nord", Json::array({ "very long" }), nullptr, &all);
        Check(hairOf(face) == "0Bliss", "'very long' picks the very long hair");
        face = resolveHair("nord", Json::array({ "short" }), nullptr, &all);
        Check(hairOf(face) == "0Angelina" || hairOf(face) == "HairFemaleNord20",
            "'short' picks short or chin length");
        face = resolveHair("nord", Json::array({ "shoulder length" }), nullptr, &all);
        Check(hairOf(face) == "0CrazyLove", "'shoulder length' picks the shoulder hair");
        face = resolveHair("nord", Json::array({ "bald" }), nullptr, &all);
        Check(hairOf(face) == "HairFemaleRedguard03", "'bald' picks the shaved shell");

        face = resolveHair("nord", Json::array({ "long" }), &bank, &all);
        Check(hairOf(face) == "0Bliss",
            "with the bank, its label (stage 6) takes 0Hourglass out of 'long'");

        Likeness::Packs::PackSet none;
        face = resolveHair("nord", Json::array({ "long" }), nullptr, &none);
        Check(hairOf(face) == "HairFemaleLongMystery" &&
                  PartInSlot(face, "hair")->candidates.front().length == "long or very long (by name)",
            "no table: the name is the last resort, marked as such");

        face = resolveHair("argonian", Json::array({ "long" }), nullptr, &all);
        const auto unresolved = std::find_if(face.unresolved.begin(), face.unresolved.end(),
            [](const auto& a_item) { return a_item.attribute == "parts.hair"; });
        Check(hairOf(face) == "ArgonianFemaleHornsTest" && PartInSlot(face, "hair")->source == "race-default" &&
                  unresolved != face.unresolved.end() &&
                  unresolved->reason.find("known to be long or very long") != std::string::npos &&
                  std::count_if(face.unresolved.begin(), face.unresolved.end(),
                      [](const auto& a_item) { return a_item.attribute == "parts.hair"; }) == 1,
            "a race with no long hair installed: race default and one unresolved line with the class");

        // --- the round: "Young nord female, blonde long hair, no scars, pale skin"
        // as the rule parser emits it (parser_tests checks the keywords).
        auto round = Json::parse(R"({
            "spec": 1,
            "identity": { "race": "nord", "sex": "female", "age": "young" },
            "parts": { "hair": { "keywords": ["long"] }, "scar": { "remove": true } },
            "colors": { "hair": "blonde", "skin": "pale" }
        })");
        face = Resolve(Spec::Parse(round), catalog, nullptr, &all);
        const auto* roundHair = PartInSlot(face, "hair");
        const auto* roundScar = PartInSlot(face, "scar");
        Check(face.raceEditorID == "NordRace" && face.female && roundHair &&
                  roundHair->candidates.front().length.find("long") == 0 &&
                  roundHair->editorID != "0Angelina",
            "the round: Nord female, a hair measured long or very long, not 0Angelina");
        Check(face.hairColorName == "Blond" && roundScar &&
                  roundScar->editorID == "MarksFemaleHumanoid00NoGash",
            "the round keeps the K10h color (blonde -> Blond) and the blank scar");
    }

    void TestK10hComplexionEyesColor()
    {
        using Likeness::Resolver::ClassifyComplexion;
        using Likeness::Resolver::ComplexionKind;
        std::cout << "[K10h] complexion, blind eyes, exact hair color, unmet words\n";

        // Classifier over the measured vanilla names.
        Check(ClassifyComplexion("Actors\\Character\\Male\\BlankDetailmap.dds") == ComplexionKind::kSmooth,
            "BlankDetailmap -> smooth");
        Check(ClassifyComplexion("Actors\\Character\\Female\\FemaleHeadDetail_Age50.dds") == ComplexionKind::kMany,
            "Detail_Age50 -> many wrinkles");
        Check(ClassifyComplexion("Actors\\Character\\Male\\MaleHeadDetail_Age40.dds") == ComplexionKind::kMedium,
            "Detail_Age40 -> medium");
        Check(ClassifyComplexion("Actors\\Character\\Male\\MaleHeadDetail_Age40Rough.dds") == ComplexionKind::kMedium,
            "Detail_Age40Rough -> medium, not few");
        Check(ClassifyComplexion("Actors\\Character\\Male\\MaleHeadDetail_Rough02.dds") == ComplexionKind::kFew,
            "Detail_Rough02 -> few");
        Check(ClassifyComplexion("Actors\\Character\\Female\\FemaleHeadDetail_Frekles.dds") == ComplexionKind::kFreckles,
            "Detail_Frekles -> freckles");
        Check(ClassifyComplexion("Actors\\Character\\KhajiitMale\\KhajiitOld.dds") == ComplexionKind::kMany,
            "KhajiitOld -> many wrinkles");
        Check(ClassifyComplexion("") == ComplexionKind::kUnknown, "empty path -> unknown");
        Check(ClassifyComplexion("Textures\\Mod\\SomethingElse.dds") == ComplexionKind::kUnknown,
            "unknown name -> never chosen");

        const auto catalog = K10hCatalog();

        // E1: age words choose by detail map, not by list position.
        const auto young = ResolveText(
            R"({"identity":{"race":"nord","sex":"female","age":"young"}})", catalog);
        Check(young.headTextureIdentifier && *young.headTextureIdentifier == "Skyrim.esm|03B522",
            "young -> the smooth complexion (SkinHeadFemaleNord)");
        const auto old = ResolveText(
            R"({"identity":{"race":"nord","sex":"female","age":"old"}})", catalog);
        Check(old.headTextureIdentifier && *old.headTextureIdentifier == "Skyrim.esm|0645DB",
            "old -> Age50 (many wrinkles)");
        const auto middle = ResolveText(
            R"({"identity":{"race":"nord","sex":"female","age":"middle"}})", catalog);
        Check(middle.headTextureIdentifier && *middle.headTextureIdentifier == "Skyrim.esm|0EAFA3",
            "middle -> Age40 (medium)");
        const auto weathered = ResolveText(
            R"({"identity":{"race":"nord","sex":"female","age":"weathered"}})", catalog);
        Check(weathered.headTextureIdentifier && *weathered.headTextureIdentifier == "Skyrim.esm|0EAFA4",
            "weathered -> Rough (few)");
        const auto none = ResolveText(R"({"identity":{"race":"nord","sex":"female"}})", catalog);
        Check(!none.headTextureIdentifier, "no age word: no complexion chosen (the character's stays)");

        const auto dunmerOld = ResolveText(
            R"({"identity":{"race":"dark elf","sex":"female","age":"old"}})", catalog);
        Check(!dunmerOld.headTextureIdentifier && HasUnresolved(dunmerOld, "identity.age"),
            "race without the variant: nothing chosen, an unresolved line says so");

        // E2: freckles take the freckled complexion when there is no freckle
        // tint, and no failure is left behind.
        const auto freckled = ResolveText(
            R"({"identity":{"race":"nord","sex":"female"},"marks":{"freckles":{"intensity":0.3}}})",
            catalog);
        Check(freckled.headTextureIdentifier && *freckled.headTextureIdentifier == "Skyrim.esm|0EAFA5",
            "freckles -> the Frekles complexion");
        Check(!HasUnresolved(freckled, "marks.freckles"),
            "freckles delivered by the complexion: no 'no freckle tint' failure");
        const auto oldFreckled = ResolveText(
            R"({"identity":{"race":"nord","sex":"female","age":"old"},"marks":{"freckles":{"intensity":0.3}}})",
            catalog);
        Check(oldFreckled.headTextureIdentifier && *oldFreckled.headTextureIdentifier == "Skyrim.esm|0645DB",
            "old + freckles: the age keeps the complexion");
        const auto randomFreckles = ResolveText(
            R"({"base":"new","identity":{"race":"nord","sex":"female","age":"old"},"marks":{"freckles":{"intensity":0.3}}})",
            catalog);
        Check(!randomFreckles.headTextureIdentifier, "base new (Random): no complexion chosen, as before");

        // E3: "blue eyes" picks two working eyes; "blind" brings the blind one.
        const auto blue = ResolveText(
            R"({"identity":{"race":"nord","sex":"female"},"parts":{"eyes":{"keywords":["blue"]}}})",
            catalog);
        const auto* blueEyes = PartInSlot(blue, "eyes");
        Check(blueEyes && blueEyes->editorID == "FemaleEyesHumanDarkBlue",
            "'blue eyes' -> FemaleEyesHumanDarkBlue, not the blind variant");
        const auto blind = ResolveText(
            R"({"identity":{"race":"nord","sex":"female"},"parts":{"eyes":{"keywords":["blind","blue"]}}})",
            catalog);
        const auto* blindEyes = PartInSlot(blind, "eyes");
        Check(blindEyes && blindEyes->editorID == "FemaleEyesHumanDarkBlueBlindRight",
            "'blind blue eyes' -> the blind variant");
        const auto randomBlue = ResolveText(
            R"({"base":"new","identity":{"race":"nord","sex":"female"},"parts":{"eyes":{"keywords":["blue"]}}})",
            catalog);
        const auto* randomEyes = PartInSlot(randomBlue, "eyes");
        Check(randomEyes && randomEyes->editorID == "FemaleEyesHumanDarkBlueBlindRight",
            "base new (Random): blind variants still compete, as before");

        // E3: "blonde" -> exact "Blond" before "Dark Blond".
        const auto blonde = ResolveText(
            R"({"identity":{"race":"nord","sex":"female"},"colors":{"hair":"blonde"}})", catalog);
        Check(blonde.hairColorName == "Blond", "'blonde' -> Blond (exact), not Dark Blond");
        const auto blond = ResolveText(
            R"({"identity":{"race":"nord","sex":"female"},"colors":{"hair":"blond"}})", catalog);
        Check(blond.hairColorName == "Blond", "'blond' -> Blond (exact)");
        const auto darkBlond = ResolveText(
            R"({"identity":{"race":"nord","sex":"female"},"colors":{"hair":"dark blond"}})", catalog);
        Check(darkBlond.hairColorName == "Dark Blond", "'dark blond' still -> Dark Blond");

        // E4: a hair word nothing installed serves is said in the result.
        const auto longHair = ResolveText(
            R"({"identity":{"race":"nord","sex":"female"},"parts":{"hair":{"keywords":["long"]}}})",
            catalog);
        const auto unmet = std::find_if(longHair.unresolved.begin(), longHair.unresolved.end(),
            [](const auto& a_item) { return a_item.attribute == "parts.hair"; });
        Check(unmet != longHair.unresolved.end() &&
                  unmet->reason.find("'long'") != std::string::npos &&
                  unmet->reason.find("hairstyle") != std::string::npos,
            "'long' with no long hair installed -> an unresolved line naming 'long'");
    }

    // ---------------------------------------------------------------------
    // K10o (D132): the vanilla hair colors, names and RGB read from
    // Skyrim.esm (CLFM HairColor01..15). No color is named just "Blond".
    // ---------------------------------------------------------------------
    void TestK10oHairColorNoExactName()
    {
        std::cout << "[K10o] hair color word with no exact name\n";
        Catalog catalog = K10hCatalog();
        catalog.colors = {
            { "Skyrim.esm|0A042C", "Dark Blond", 0x383B2C, true },
            { "Skyrim.esm|0A042D", "Light Blond", 0x433D2E, true },
            { "Skyrim.esm|0A042E", "Honey Blond", 0x393728, true },
            { "Skyrim.esm|0A042F", "Bright Blond", 0x514D39, true },
            { "Skyrim.esm|0A0430", "Chestnut", 0x42352D, true },
            { "Skyrim.esm|0A0431", "Auburn", 0x302321, true },
            { "Skyrim.esm|0A0432", "Medium Brown", 0x2F2924, true },
            { "Skyrim.esm|0A0433", "Dark Brown", 0x272623, true },
            { "Skyrim.esm|0A0434", "Black", 0x1A1C1C, true },
            { "Skyrim.esm|0A0435", "Blue Black", 0x141418, true },
            { "Skyrim.esm|0A0436", "Steel Grey", 0x2B3133, true },
            { "Skyrim.esm|0A0437", "Grey", 0x464B55, true },
            { "Skyrim.esm|0A0438", "Bright Grey", 0x5A5F69, true },
            { "Skyrim.esm|0A0439", "Platinum Blond", 0x5C5850, true },
            { "Skyrim.esm|0F7565", "Black", 0x101212, true },
        };
        auto& ids = catalog.races.front().female.hairColorIds;
        ids.clear();
        for (const auto& color : catalog.colors) {
            ids.push_back(color.formIdentifier);
        }
        const auto hairOf = [&](const char* a_word) {
            return ResolveText(std::format(
                R"({{"identity":{{"race":"nord","sex":"female"}},"colors":{{"hair":"{}"}}}})",
                a_word), catalog);
        };
        const auto hasNote = [](const ResolvedFace& a_face, const std::string& a_text) {
            return std::any_of(a_face.notes.begin(), a_face.notes.end(),
                [&](const std::string& a_note) { return a_note.find(a_text) != std::string::npos; });
        };

        for (const char* word : { "blonde", "blond" }) {
            const auto face = hairOf(word);
            Check(face.hairColorName.find("Blond") != std::string::npos &&
                      face.hairColorName != "Dark Blond",
                std::format("'{}' -> a Blond that is not Dark Blond (got '{}')", word,
                    face.hairColorName));
            Check(face.hairColorName == "Platinum Blond" &&
                      face.hairColorIdentifier == "Skyrim.esm|0A0439",
                std::format("'{}' -> Platinum Blond, nearest to #C9B380", word));
            Check(hasNote(face, "nearest to #C9B380 among 5 names") &&
                      hasNote(face, "Platinum Blond=") && hasNote(face, "Dark Blond="),
                std::format("'{}': the note names the winner and the candidates", word));
        }
        Check(hairOf("dark blond").hairColorName == "Dark Blond", "'dark blond' -> Dark Blond (exact)");

        // Controls: what they gave before K10o.
        Check(hairOf("red").hairColorName == "Auburn", "'red' -> Auburn (alias, exact)");
        const auto black = hairOf("black");
        Check(black.hairColorName == "Black" && black.hairColorIdentifier == "Skyrim.esm|0A0434",
            "'black' -> Black (exact, first by formIdentifier)");
        const auto platinum = hairOf("platinum");
        Check(platinum.hairColorName == "Platinum Blond" && !hasNote(platinum, "nearest to"),
            "one candidate by substring: taken as before, no distance note");
        // Two candidates and no reference RGB for the word: the first by
        // formIdentifier, as before.
        const auto dark = hairOf("dark");
        Check(dark.hairColorName == "Dark Blond" && !hasNote(dark, "nearest to"),
            "no reference RGB ('dark'): first by formIdentifier, as before");
        // Two candidates with a reference: the rule picks the same one the
        // old order did here (Medium Brown sorts first and is nearer).
        Check(hairOf("brown").hairColorName == "Medium Brown", "'brown' -> Medium Brown");
    }

    void TestIntegrationWithRealDump(const std::string& a_path)
    {
        std::cout << "[4] integration against the real Fase 1 dump\n";
        std::ifstream stream(a_path, std::ios::binary);
        if (!stream) {
            std::cout << "  SKIP  dump not found at " << a_path << "\n";
            return;
        }
        const auto dump    = Json::parse(stream);
        const auto catalog = Likeness::CatalogModel::LoadFromDumpJson(dump);
        std::cout << "  info  " << catalog.headParts.size() << " head parts, "
                  << catalog.colors.size() << " colors, " << catalog.races.size()
                  << " playable races\n";
        Check(!catalog.headParts.empty() && !catalog.races.empty(), "real dump loads");

        auto spec = Spec::Parse(Json::parse(R"({
            "identity": { "race": "nord", "sex": "female", "weight": 40 },
            "shape": { "descriptors": { "jaw_strength": 0.4, "cheekbone_height": 0.3 } },
            "parts": { "hair": { "keywords": ["long"] }, "eyes": { "keywords": ["blue"] } },
            "colors": { "hair": "blond", "skin": "pale" },
            "makeup": { "lips": { "color": "red", "intensity": 0.5 } }
        })"));
        const auto face = Resolve(spec, catalog);
        Check(face.raceEditorID == "NordRace", "nord resolves on the real catalog");
        Check(PartInSlot(face, "hair") != nullptr, "hair resolves on the real catalog");
        Check(PartInSlot(face, "face") != nullptr, "face default present");
        Check(face.hairColorIdentifier.has_value(), "hair color resolves");
        Check(!face.tints.empty(), "tints resolve");

        // Bridge to the Tier 1 writer: every reference the resolver picked
        // must clear the Jslot resolvability gate against the same catalog.
        Likeness::Jslot::CatalogIndex index;
        for (const auto& part : catalog.headParts) {
            index.AddHeadPart(part.formIdentifier);
        }
        Likeness::Jslot::WriterChoices choices;
        for (const auto& part : face.headParts) {
            choices.headPartIdentifiers.push_back(part.formIdentifier);
        }
        choices.version = Likeness::Jslot::ObservedVersionBlock();
        const auto preset     = Likeness::Jslot::BuildPreset(choices);
        const auto unresolved = Likeness::Jslot::FindUnresolvedReferences(preset, index);
        Check(unresolved.empty(), "resolver output clears the writer's resolvability gate");

        // D032 (2026-08-10, in-game round): "dark elf" fell back to NordRace
        // silently - the vanilla RACE record's own name is "Dunmer", not
        // "Dark Elf", and nothing in PickRace tried an alias. Reproduced
        // here against the real catalog, not a synthetic fixture.
        {
            auto darkElfSpec = Spec::Parse(Json::parse(R"({
                "identity": { "race": "dark elf", "sex": "female" }
            })"));
            const auto darkElfFace = Resolve(darkElfSpec, catalog);
            Check(darkElfFace.raceEditorID == "DarkElfRace",
                "D032: 'dark elf' resolves to the real Dunmer race via alias, "
                "not a silent NordRace fallback");
            Check(!HasUnresolved(darkElfFace, "identity.race"),
                "D032: no more UNRESOLVED identity.race for 'dark elf'");
        }

        // D032: the keyword "red" used to match "BnPfemaletentaclered" (a
        // substring hit with nothing to do with red eyes - "red" is not a
        // token ParserVocab::Tokenize would ever produce from that
        // all-lowercase run) and won a score tie over the real
        // "FemaleEyesDarkElfRed" by alphabetically-lower formIdentifier.
        // Whole-token matching must reject that false positive. It does NOT
        // guarantee a specific winner among candidates that are ALL genuine
        // matches - this catalog also has "BnPDaedraRed" (a real installed
        // eye texture, "red" is a real token via the Daedra/Red case
        // boundary) - so the assertion only checks the false positive lost,
        // not which of the remaining genuine matches wins the tie.
        if (std::any_of(catalog.headParts.begin(), catalog.headParts.end(),
                [](const auto& a_part) { return a_part.editorID == "BnPfemaletentaclered"; })) {
            auto redEyesSpec = Spec::Parse(Json::parse(R"({
                "identity": { "race": "dark elf", "sex": "female" },
                "parts": { "eyes": { "keywords": ["red"] } }
            })"));
            const auto redEyesFace = Resolve(redEyesSpec, catalog);
            const auto* eyes = PartInSlot(redEyesFace, "eyes");
            Check(eyes != nullptr && eyes->editorID != "BnPfemaletentaclered",
                "D032: 'red' eyes no longer picks the confirmed false "
                "positive (BnPfemaletentaclered) - whatever wins the tie "
                "among the remaining genuine matches is a separate, "
                "untouched concern");
        } else {
            std::cout << "  (BnPfemaletentaclered not in this dump - "
                          "D032 false-positive check skipped)\n";
        }

        for (const auto& item : face.unresolved) {
            std::cout << "  info  unresolved on real catalog: " << item.attribute << " ("
                      << item.reason << ")\n";
        }
    }
}

int main(int a_argc, char** a_argv)
{
    std::cout << "resolver_tests - Fase 4 unit suite\n";

    // The descriptor tables are data (Core/Packs.h): load the core pack the way
    // the runtime would, from the repository copy (tests run from plugin-skse/).
    Likeness::Packs::SetRuntimeOverride(
        Likeness::Packs::LoadFromPath("../data/packs/core.json"));
    if (!Likeness::Packs::RuntimePacks().Loaded()) {
        std::cout << "FAIL: ../data/packs/core.json did not load\n";
        return 1;
    }

    TestRichCatalog();
    TestDeterminism();
    TestPoorCatalogAndImpossible();
    TestWriterBridge();
    TestRaceValidity();
    TestRnamFilterInPick();
    TestT011Hardening();
    TestKeywordScoreWordBoundary();
    TestKeywordNeighbouringSpelling();
    TestBlankVariant();
    TestBeastRaceBlanks();
    TestSliderCatalogParse();
    TestSliderCatalogRealFiles();
    TestExtendedSlidersPresent();
    TestTriFilterInResolver();
    TestExtendedSlidersAbsent();
    TestCorpusDescriptorExpansion();
    TestSoftSaturation();
    TestHairBankModel();
    TestHairBankRequest();
    TestHairBankResolve();
    TestHairBankPhrasesAndFixtures();
    TestK10jHairLength();
    TestK10hComplexionEyesColor();
    TestK10oHairColorNoExactName();
    if (a_argc > 1) {
        TestIntegrationWithRealDump(a_argv[1]);
    } else {
        std::cout << "[4] integration: no dump path given - skipped\n";
    }

    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES") << " ("
              << (g_checks - g_failures) << "/" << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}
