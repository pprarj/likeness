// Offline unit tests for Core/KeepCurrent: "what the description does not
// cite stays as it is on the character" (D094) and "weight changes only with
// a weight word" (D095).
//
// Covers: identity filled from the character (a spec word wins), the merge
// (a described field wins, an absent one stays the character's), the cases
// that keep nothing (other race/sex, "base": "new"), and the .jslot
// round-trip of a merged preset (the writer contract - parse, re-serialize,
// MATCH) plus the resolvability gate against the character's own forms.

#include "Api/ApiCore.h"
#include "Core/AttrSpec.h"
#include "Core/CatalogModel.h"
#include "Core/Jslot.h"
#include "Core/KeepCurrent.h"
#include "Core/Resolver.h"
#include "Core/ResultPayload.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using Likeness::AttrSpec::Spec;
using Likeness::CatalogModel::Catalog;
using Likeness::CatalogModel::HeadPartEntry;
using Likeness::CatalogModel::PartType;
using Likeness::CatalogModel::RaceEntry;
using Likeness::KeepCurrent::ActorFace;
using Likeness::KeepCurrent::FillIdentity;
using Likeness::KeepCurrent::Merge;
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

    bool HasNote(const std::vector<std::string>& a_notes, const std::string& a_prefix)
    {
        return std::any_of(a_notes.begin(), a_notes.end(),
            [&](const std::string& a_note) { return a_note.rfind(a_prefix, 0) == 0; });
    }

    std::string NoteStarting(const std::vector<std::string>& a_notes, const std::string& a_prefix)
    {
        for (const auto& note : a_notes) {
            if (note.rfind(a_prefix, 0) == 0) {
                return note;
            }
        }
        return "";
    }

    const Likeness::Resolver::ResolvedPart* PartInSlot(
        const ResolvedFace& a_face, const std::string& a_slot)
    {
        const auto it = std::find_if(a_face.headParts.begin(), a_face.headParts.end(),
            [&](const auto& a_part) { return a_part.slot == a_slot; });
        return it != a_face.headParts.end() ? &*it : nullptr;
    }

    const Likeness::Resolver::ResolvedTint* TintAt(const ResolvedFace& a_face, std::int64_t a_index)
    {
        const auto it = std::find_if(a_face.tints.begin(), a_face.tints.end(),
            [&](const auto& a_tint) { return a_tint.index == a_index; });
        return it != a_face.tints.end() ? &*it : nullptr;
    }

    // Same shape as the resolver suite's catalog: one playable race with
    // female and male defaults, a few parts per slot, three hair colors and
    // six tint layers.
    Catalog TestCatalog()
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
            part("Test.esm|000101", "FemaleHeadTest", PartType::kFace, true),
            part("Test.esm|000102", "FemaleMouthTest", PartType::kMisc, true),
            part("Test.esm|000301", "FemaleEyesBlue", PartType::kEyes, true),
            part("Test.esm|000302", "FemaleEyesGreen", PartType::kEyes, true),
            part("Test.esm|000401", "FemaleBrowsThin", PartType::kEyebrows, true),
            part("Test.esm|000402", "FemaleBrowsThick", PartType::kEyebrows, true),
            part("Test.esm|000901", "MaleHeadTest", PartType::kFace, false),
            part("Test.esm|000902", "MaleHairShort", PartType::kHair, false),
            part("Test.esm|000903", "MaleEyesBrown", PartType::kEyes, false),
            part("Test.esm|000904", "MaleBrows", PartType::kEyebrows, false),
            part("Test.esm|000905", "MaleBeardShort", PartType::kFacialHair, false),
            part("Test.esm|000906", "MaleBeardLong", PartType::kFacialHair, false),
            part("Test.esm|000501", "HairLineShortBob", PartType::kMisc, true),
            part("Test.esm|000502", "HairLineLongWavy", PartType::kMisc, true),
            part("Test.esm|000503", "HairColliderShortBob", PartType::kMisc, true),
        };
        // Hairlines and colliders are extras: not playable, so the resolver
        // never picks them; the hairs name them in their extra lists, and the
        // hairline names the collider (an extra of an extra).
        for (auto& entry : out.headParts) {
            if (entry.formIdentifier == "Test.esm|000501" ||
                entry.formIdentifier == "Test.esm|000502" ||
                entry.formIdentifier == "Test.esm|000503") {
                entry.playable  = false;
                entry.extraPart = true;
            }
            if (entry.formIdentifier == "Test.esm|000210") {
                entry.extraPartIds = { "Test.esm|000501" };
            }
            if (entry.formIdentifier == "Test.esm|000201") {
                entry.extraPartIds = { "Test.esm|000502" };
            }
            if (entry.formIdentifier == "Test.esm|000501") {
                entry.extraPartIds = { "Test.esm|000503" };
            }
        }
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
        race.female.defaultHeadPartIds = { "Test.esm|000101", "Test.esm|000102",
            "Test.esm|000301", "Test.esm|000210", "Test.esm|000401" };
        race.female.hairColorIds = { "Test.esm|000701", "Test.esm|000702", "Test.esm|000703" };
        race.female.tints = {
            { 24, "SkinTone", "Tint/SkinTone.dds", 0xDDDDDD },
            { 26, "EyeSocketUpper", "Tint/UpperSocket.dds", 0x000000 },
            { 31, "LipColor", "Tint/Lips.dds", 0x774444 },
            { 36, "Eyeliner", "Tint/Eyeliner.dds", 0x000000 },
            { 44, "Paint", "Tint/WarPaint_01.dds", 0x2244AA },
            { 54, "Dirt", "Tint/Dirt_01.dds", 0x403020 },
        };
        race.male.defaultHeadPartIds = { "Test.esm|000901", "Test.esm|000902",
            "Test.esm|000903", "Test.esm|000904" };
        race.male.hairColorIds = race.female.hairColorIds;
        race.male.tints        = race.female.tints;
        out.races.push_back(std::move(race));
        return out;
    }

    // The character: female TestRace with her own (non-default) eyes and
    // brows, her own hair color, morphs, presets, head texture and tints.
    ActorFace TestActor()
    {
        ActorFace actor;
        actor.raceIdentifier = "Test.esm|000001";
        actor.female         = true;
        actor.weight         = 72.0;
        actor.headParts = {
            { "Test.esm|000101", "FemaleHeadTest", static_cast<int>(PartType::kFace) },
            { "Test.esm|000102", "FemaleMouthTest", static_cast<int>(PartType::kMisc) },
            { "Test.esm|000302", "FemaleEyesGreen", static_cast<int>(PartType::kEyes) },
            { "Test.esm|000210", "HairFemaleShortBob", static_cast<int>(PartType::kHair) },
            { "Test.esm|000402", "FemaleBrowsThick", static_cast<int>(PartType::kEyebrows) },
        };
        actor.hairColorRGB          = 0x431313;
        actor.hairColorIdentifier   = "Test.esm|000702";
        actor.headTextureIdentifier = "Test.esm|000801";
        actor.morphs.assign(19, 0.25f);
        actor.presets = { 1, 2, 3, 4 };
        // TintMask::Type values: 6 skin tone, 1 lips, 7 warpaint.
        actor.tints = {
            { 24, "Tint/SkinTone.dds", 0xFF112233u, 6 },
            { 31, "Tint/Lips.dds", 0xAA556677u, 1 },
            { 44, "Tint/WarPaint_01.dds", 0xFF000000u, 7 },
        };
        return actor;
    }

    // Generate as the Applier runs it: fill identity, resolve, merge.
    ResolvedFace Generate(const std::string& a_specText, const ActorFace& a_actor,
        const Catalog& a_catalog)
    {
        const auto described = Spec::Parse(Json::parse(a_specText));
        std::vector<std::string> notes;
        const auto filled = FillIdentity(described, a_actor, a_catalog, notes);
        auto face = Likeness::Resolver::Resolve(filled, a_catalog, nullptr);
        face.notes.insert(face.notes.begin(), notes.begin(), notes.end());
        return Merge(described, face, a_actor, a_catalog);
    }

    // K10h (D109): an age word's complexion wins over the character's; no
    // age word keeps the character's.
    void TestComplexionFromAge()
    {
        std::cout << "[K10h] complexion: an age word wins, none keeps the character's\n";
        auto catalog = TestCatalog();
        catalog.races[0].female.faceTextures = {
            { "Test.esm|000800", "Actors\\Character\\Male\\BlankDetailmap.dds" },
            { "Test.esm|000801", "Actors\\Character\\Female\\FemaleHeadDetail_Age50.dds" },
        };
        const auto actor = TestActor();  // her own complexion: Test.esm|000801 (old)

        const auto young = Generate(R"({"identity":{"age":"young"}})", actor, catalog);
        Check(young.headTextureIdentifier && *young.headTextureIdentifier == "Test.esm|000800",
            "'young' replaces the character's old complexion with the smooth one");
        Check(NoteStarting(young.notes, "kept from your character: ").find("complexion") ==
                  std::string::npos,
            "the complexion is not reported as kept");

        const auto plain = Generate(R"({"parts":{"hair":{"keywords":["wavy"]}}})", actor, catalog);
        Check(plain.headTextureIdentifier && *plain.headTextureIdentifier == "Test.esm|000801",
            "no age word: the character's complexion stays");
    }

    void TestIdentity()
    {
        std::cout << "[1] identity from the character\n";
        const auto catalog = TestCatalog();
        auto actor  = TestActor();
        actor.female = false;

        std::vector<std::string> notes;
        const auto filled = FillIdentity(Spec::Parse(Json::parse(R"({"spec":1})")), actor,
            catalog, notes);
        Check(filled.sex && *filled.sex == "male", "no sex word: sex is the character's (male)");
        Check(HasNote(notes, "sex from your character: male"),
            "note reads 'sex from your character: male'");
        Check(filled.race && *filled.race == "TestRace", "no race word: race is the character's");
        Check(filled.weight && *filled.weight == 72.0, "no weight word: weight is the character's");
        Check(HasNote(notes, "weight from your character: 72.0"), "weight note names the value");

        std::vector<std::string> notes2;
        const auto worded = FillIdentity(Spec::Parse(Json::parse(
            R"({"identity":{"sex":"female","weight":30}})")), actor, catalog, notes2);
        Check(worded.sex && *worded.sex == "female", "a sex word wins over the character");
        Check(worded.weight && *worded.weight == 30.0, "a weight word wins over the character");
        Check(!HasNote(notes2, "sex from your character"), "no sex note when the text has one");
        Check(!HasNote(notes2, "weight from your character"), "no weight note when the text has one");

        auto stranger = TestActor();
        stranger.raceIdentifier = "Other.esp|000777";
        std::vector<std::string> notes3;
        const auto unknownRace = FillIdentity(Spec::Parse(Json::parse(R"({"spec":1})")),
            stranger, catalog, notes3);
        Check(!unknownRace.race, "a race the catalog does not list is not invented");
        Check(HasNote(notes3, "race: your character's race"), "and the note says so");
    }

    void TestMergeKeepsWhatIsNotDescribed()
    {
        std::cout << "[2] merge: described wins, absent stays the character's\n";
        const auto catalog = TestCatalog();
        const auto actor   = TestActor();
        const auto face = Generate(R"({"parts":{"hair":{"keywords":["wavy"]}}})", actor, catalog);

        const auto* hair = PartInSlot(face, "hair");
        Check(hair && hair->formIdentifier == "Test.esm|000201" && hair->source == "keyword-match",
            "described hair comes from the description");
        const auto* eyes = PartInSlot(face, "eyes");
        Check(eyes && eyes->formIdentifier == "Test.esm|000302" && eyes->source == "kept",
            "undescribed eyes are the character's (green), not the race default (blue)");
        const auto* brows = PartInSlot(face, "brows");
        Check(brows && brows->formIdentifier == "Test.esm|000402", "undescribed brows are the character's");
        Check(std::count_if(face.headParts.begin(), face.headParts.end(),
                  [](const auto& a_part) { return a_part.slot == "hair"; }) == 1,
            "one hair only - the character's is replaced, not doubled");
        Check(face.hairColorRGB && *face.hairColorRGB == 0x431313, "undescribed hair color is the character's");
        Check(face.headTextureIdentifier && *face.headTextureIdentifier == "Test.esm|000801",
            "head texture is the character's");
        Check(std::all_of(face.morphs.begin(), face.morphs.end(),
                  [](float a_value) { return a_value == 0.25f; }),
            "every undescribed morph is the character's");
        Check(face.presets[0] == 1 && face.presets[3] == 4, "face presets are the character's");
        Check(face.weight == 72.0, "no weight word: the character's weight");
        Check(face.female, "no sex word: the character's sex (female)");
        const auto* skin = TintAt(face, 24);
        Check(skin && skin->colorARGB == 0xFF112233u, "undescribed skin tone is the character's");
        const auto* lips = TintAt(face, 31);
        Check(lips && lips->colorARGB == 0xAA556677u, "undescribed lips are the character's");
        const auto kept = NoteStarting(face.notes, "kept from your character: ");
        Check(kept.find("eyes") != std::string::npos && kept.find("hair color") != std::string::npos,
            "kept note lists eyes and hair color: " + kept);
        const auto generated = NoteStarting(face.notes, "from the description: ");
        Check(generated == "from the description: hair", "generated note lists only hair: " + generated);
        Check(HasNote(face.notes, "sex from your character: female"), "sex note present");
    }

    void TestDescribedTintsAndMorphs()
    {
        std::cout << "[3] merge: described tints and morphs\n";
        const auto catalog = TestCatalog();
        const auto actor   = TestActor();
        const auto face = Generate(
            R"({"shape":{"axes":{"nose_up_down":0.6}},"colors":{"skin":"#808080"},)"
            R"("marks":{"warpaint":{"intensity":0}}})",
            actor, catalog);
        Check(face.morphs[1] == 0.6f, "described axis takes the description's value");
        Check(face.morphs[0] == 0.25f && face.morphs[2] == 0.25f, "the other morphs stay the character's");
        const auto* skin = TintAt(face, 24);
        Check(skin && skin->colorARGB != 0xFF112233u, "described skin color replaces the character's");
        const auto* paint = TintAt(face, 44);
        Check(paint && (paint->colorARGB >> 24) == 0, "'no warpaint' clears the character's warpaint");
        const auto* lips = TintAt(face, 31);
        Check(lips && lips->colorARGB == 0xAA556677u, "undescribed lips stay the character's");
    }

    void TestKeepsNothing()
    {
        std::cout << "[4] merge: cases that keep nothing of the face\n";
        const auto catalog = TestCatalog();
        const auto actor   = TestActor();

        const auto male = Generate(R"({"identity":{"sex":"male"}})", actor, catalog);
        const auto* maleHair = PartInSlot(male, "hair");
        Check(maleHair && maleHair->formIdentifier == "Test.esm|000902",
            "another sex: the male race default, never the character's female hair");
        Check(HasNote(male.notes, "kept nothing of your character's face"), "and the note says why");
        Check(male.weight == 72.0, "the weight is still the character's");

        const auto fresh = Generate(R"({"base":"new","identity":{"sex":"female"}})", actor, catalog);
        const auto* eyes = PartInSlot(fresh, "eyes");
        Check(eyes && eyes->formIdentifier == "Test.esm|000301", "base new: race-default eyes");
        Check(HasNote(fresh.notes, "base new"), "base new note");
        Check(fresh.weight == 72.0, "base new still keeps the weight (no weight word)");

        const auto warned = Spec::Parse(Json::parse(R"({"base":"other"})"));
        Check(!warned.newFace && !warned.parseWarnings.empty(), "unknown base value warns, current used");
        const auto quiet = Spec::Parse(Json::parse(R"({"base":"current"})"));
        Check(!quiet.newFace && quiet.parseWarnings.empty(), "base current parses without warning");
    }

    void TestRoundTrip()
    {
        std::cout << "[5] merged preset: .jslot round-trip and gate\n";
        const auto catalog = TestCatalog();
        const auto actor   = TestActor();
        const auto face = Generate(R"({"parts":{"hair":{"keywords":["wavy"]}},)"
                                   R"("shape":{"axes":{"nose_up_down":0.6}}})",
            actor, catalog);
        const auto preset = Likeness::Jslot::BuildPreset(Likeness::Resolver::ToWriterChoices(face));
        const auto text   = preset.ToText();
        const auto tree   = Json::parse(text);
        const auto again  = Likeness::Jslot::Preset::Parse(tree).Serialize();
        Check(again == tree, "parse(ToText) re-serializes to the same tree (MATCH)");
        Check(Likeness::Jslot::Preset::Parse(again).Serialize() == again, "second pass is stable");

        Likeness::Jslot::CatalogIndex index;
        for (const auto& part : catalog.headParts) {
            index.AddHeadPart(part.formIdentifier);
        }
        index.AddTextureSet("Test.esm|000801");
        Check(Likeness::Jslot::FindUnresolvedReferences(preset, index).empty(),
            "every kept reference resolves against the installed forms");
        Likeness::Jslot::CatalogIndex noTexture;
        for (const auto& part : catalog.headParts) {
            noTexture.AddHeadPart(part.formIdentifier);
        }
        Check(!Likeness::Jslot::FindUnresolvedReferences(preset, noTexture).empty(),
            "the gate still refuses a head texture that is not installed");
    }

    bool HasPart(const ResolvedFace& a_face, const std::string& a_identifier)
    {
        return std::any_of(a_face.headParts.begin(), a_face.headParts.end(),
            [&](const auto& a_part) { return a_part.formIdentifier == a_identifier; });
    }

    // The character with the short bob's hairline and its collider on top of
    // the hair (the engine lists extras among the NPC's head parts).
    ActorFace ActorWithHairline()
    {
        auto actor = TestActor();
        actor.headParts.push_back({ "Test.esm|000501", "HairLineShortBob",
            static_cast<int>(PartType::kMisc) });
        actor.headParts.push_back({ "Test.esm|000503", "HairColliderShortBob",
            static_cast<int>(PartType::kMisc) });
        return actor;
    }

    void TestExtraPartsLeaveWithTheirPart()
    {
        std::cout << "[6] a replaced part takes its extra parts with it\n";
        const auto catalog = TestCatalog();

        const auto swapped = Generate(R"({"parts":{"hair":{"keywords":["wavy"]}}})",
            ActorWithHairline(), catalog);
        const auto* hair = PartInSlot(swapped, "hair");
        Check(hair && hair->formIdentifier == "Test.esm|000201", "the new hair is in");
        Check(!HasPart(swapped, "Test.esm|000501"), "the old hair's hairline is gone");
        Check(!HasPart(swapped, "Test.esm|000503"), "its collider (extra of an extra) is gone");
        Check(!HasPart(swapped, "Test.esm|000502"),
            "the new hair's own extras are not written (RaceMenu does not write them)");
        Check(HasPart(swapped, "Test.esm|000102"), "the mouth (kMisc, not an extra) stays");
        Check(HasNote(swapped.notes, "2 extra part(s) of the part(s) the description replaces"),
            "the note counts the extras that left");
        Check(NoteStarting(swapped.notes, "kept from your character: ").find("extra") ==
                  std::string::npos,
            "the kept note does not list an extra that left");

        const auto kept = Generate(R"({"colors":{"skin":"#808080"}})", ActorWithHairline(), catalog);
        Check(HasPart(kept, "Test.esm|000501") && HasPart(kept, "Test.esm|000503"),
            "the hair stays: its hairline and collider stay");
        const auto* hairline = PartInSlot(kept, "extra");
        Check(hairline != nullptr, "a kept extra reads 'extra', not 'mouth'");
        Check(PartInSlot(kept, "mouth") && PartInSlot(kept, "mouth")->formIdentifier == "Test.esm|000102",
            "the mouth still reads 'mouth'");
        const auto keptNote = NoteStarting(kept.notes, "kept from your character: ");
        Check(keptNote.find("extra") != std::string::npos && keptNote.find("mouth") != std::string::npos,
            "the kept note lists both: " + keptNote);

        // An extra a part that stays also pulls in is not dropped.
        auto shared = catalog;
        for (auto& entry : shared.headParts) {
            if (entry.formIdentifier == "Test.esm|000102") {
                entry.extraPartIds = { "Test.esm|000501" };
            }
        }
        const auto sharedFace = Generate(R"({"parts":{"hair":{"keywords":["wavy"]}}})",
            ActorWithHairline(), shared);
        Check(HasPart(sharedFace, "Test.esm|000501"),
            "an extra that a staying part also pulls in stays");

        // A beard swapped for another: nothing extra to take.
        ActorFace man = TestActor();
        man.female    = false;
        man.headParts = {
            { "Test.esm|000901", "MaleHeadTest", static_cast<int>(PartType::kFace) },
            { "Test.esm|000902", "MaleHairShort", static_cast<int>(PartType::kHair) },
            { "Test.esm|000903", "MaleEyesBrown", static_cast<int>(PartType::kEyes) },
            { "Test.esm|000904", "MaleBrows", static_cast<int>(PartType::kEyebrows) },
            { "Test.esm|000905", "MaleBeardShort", static_cast<int>(PartType::kFacialHair) },
        };
        const auto bearded = Generate(R"({"parts":{"facial_hair":{"keywords":["long"]}}})",
            man, catalog);
        Check(HasPart(bearded, "Test.esm|000906") && !HasPart(bearded, "Test.esm|000905"),
            "the beard is swapped");
        Check(HasPart(bearded, "Test.esm|000902") && HasPart(bearded, "Test.esm|000904"),
            "the rest of the character stays");
        Check(!HasNote(bearded.notes, "extra part(s)"), "no extra to take: no note");
    }

    // K10b E1: "no beard" puts the catalog's blank variant where the
    // character's part was; keeping the character's own is the failure.
    void TestRemoveSign()
    {
        std::cout << "[5b] removal: the blank variant replaces the character's part\n";
        auto catalog = TestCatalog();
        const auto part = [](const char* a_id, const char* a_edid, PartType a_type, bool a_female) {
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
        // The blank of each slot, one per sex, found in runtime by its name.
        catalog.headParts.push_back(part("Test.esm|000907", "MaleBeardNoBeard", PartType::kFacialHair, false));
        catalog.headParts.push_back(part("Test.esm|000601", "FemaleMarksNoGash", PartType::kScar, true));
        catalog.headParts.push_back(part("Test.esm|000602", "FemaleMarksClaw", PartType::kScar, true));

        ActorFace man = TestActor();
        man.female    = false;
        man.headParts = {
            { "Test.esm|000901", "MaleHeadTest", static_cast<int>(PartType::kFace) },
            { "Test.esm|000902", "MaleHairShort", static_cast<int>(PartType::kHair) },
            { "Test.esm|000903", "MaleEyesBrown", static_cast<int>(PartType::kEyes) },
            { "Test.esm|000904", "MaleBrows", static_cast<int>(PartType::kEyebrows) },
            { "Test.esm|000905", "MaleBeardShort", static_cast<int>(PartType::kFacialHair) },
        };

        // The description says nothing: the character keeps the beard.
        const auto untouched = Generate(R"({"colors":{"skin":"#808080"}})", man, catalog);
        Check(HasPart(untouched, "Test.esm|000905"), "no removal: the character's beard stays");
        Check(untouched.removed.empty(), "no removal: removed is empty");

        const auto shaved = Generate(R"({"parts":{"facial_hair":{"remove":true}}})", man, catalog);
        const auto* beard = PartInSlot(shaved, "facial_hair");
        Check(beard && beard->formIdentifier == "Test.esm|000907", "'no beard': the blank beard is the part");
        Check(beard && beard->source == "blank", "its source reads 'blank'");
        Check(!HasPart(shaved, "Test.esm|000905"), "the character's own beard is NOT kept");
        Check(shaved.removed == std::vector<std::string>({ "facial_hair" }), "ResolvedFace.removed names the slot");
        Check(HasPart(shaved, "Test.esm|000902") && HasPart(shaved, "Test.esm|000904"),
            "the rest of the character stays");

        // The sign is read next to keywords for another slot.
        const auto both = Generate(R"({"parts":{"facial_hair":{"remove":true},"hair":{"keywords":["short"]}}})",
            man, catalog);
        Check(PartInSlot(both, "facial_hair") && PartInSlot(both, "facial_hair")->source == "blank",
            "removal beside another slot's keywords");

        // A sex with no blank variant is reported, never solved by dropping the part.
        ActorFace woman = TestActor();
        woman.headParts.push_back({ "Test.esm|000602", "FemaleMarksClaw", static_cast<int>(PartType::kScar) });
        const auto noBlank = Generate(R"({"parts":{"facial_hair":{"remove":true}}})", woman, catalog);
        Check(!PartInSlot(noBlank, "facial_hair"), "no blank beard for this sex: no part is invented");

        // K10c (B13 item 2): "no beard" for a character with no beard asked for
        // something already true - no UNRESOLVED warning, a note instead.
        const auto hasNoBlankMiss = [](const ResolvedFace& a_face) {
            return std::any_of(a_face.unresolved.begin(), a_face.unresolved.end(),
                [](const auto& a_item) { return a_item.reason.find("no blank variant") != std::string::npos; });
        };
        Check(!hasNoBlankMiss(noBlank), "the woman has no beard: no 'no blank variant' warning");
        // K10n (D127): this catalog has no woman's beard at all, so the
        // resolver itself says the slot does not exist for her.
        Check(HasNote(noBlank.notes, "parts.facial_hair: your character has none") ||
                  HasNote(noBlank.notes, "parts.facial_hair: this race and sex has no facial_hair"),
            "and a note says there was nothing to remove");

        // The warning stays when the character HAS a part in the slot and the
        // catalog has no blank to put in its place.
        auto bareCatalog = catalog;
        std::erase_if(bareCatalog.headParts, [](const HeadPartEntry& a_entry) {
            return a_entry.formIdentifier == "Test.esm|000907";
        });
        const auto stuck = Generate(R"({"parts":{"facial_hair":{"remove":true}}})", man, bareCatalog);
        Check(hasNoBlankMiss(stuck), "the man HAS a beard and no blank exists: the warning stays");
        Check(!HasNote(stuck.notes, "parts.facial_hair: your character has none"),
            "and no 'has none' note is written for him");
        Check(HasPart(stuck, "Test.esm|000905"), "his own beard is still kept (never dropped)");

        // A scar request on a character with no scar: silent too.
        const auto noScarToRemove = Generate(R"({"parts":{"scar":{"remove":true}}})", man, bareCatalog);
        Check(!hasNoBlankMiss(noScarToRemove), "'no scars' for a man with no scar and no blank: no warning");

        // The scar: the character's claw goes, the blank comes in.
        const auto noScar = Generate(R"({"parts":{"scar":{"remove":true}}})", woman, catalog);
        const auto* scar  = PartInSlot(noScar, "scar");
        Check(scar && scar->formIdentifier == "Test.esm|000601", "'no scars': the blank scar replaces the claw");
        Check(!HasPart(noScar, "Test.esm|000602"), "the character's scar is not kept");

        // A later keyword for the slot is a request for a part, not a removal.
        const auto asked = Generate(R"({"parts":{"scar":{"keywords":["claw"]}}})", woman, catalog);
        Check(PartInSlot(asked, "scar") && PartInSlot(asked, "scar")->formIdentifier == "Test.esm|000602",
            "a scar keyword resolves to its part, not the blank");
        Check(asked.removed.empty(), "and removed stays empty");
    }

    using Likeness::KeepCurrent::CustomSlider;

    // Generate with extended sliders the description moved. The test catalog
    // carries no slider data, so the described sliders are put on the
    // resolved face the way the resolver would have left them.
    // K10q (D133): "with a scar" / "with a beard" and no style word. The
    // character's own part that shows stays; a blank one is replaced.
    void TestShowSign()
    {
        std::cout << "[5c] show sign: a part that shows (K10q, D133)\n";
        constexpr const char* kKhajiit = "Skyrim.esm|013745";
        constexpr const char* kNord    = "Skyrim.esm|013746";
        Catalog catalog;
        const auto part = [](const char* a_id, const char* a_edid, PartType a_type,
                              const char* a_race, bool a_meshless) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.male           = true;
            entry.validRaceIds   = { a_race };
            entry.meshless       = a_meshless;
            return entry;
        };
        catalog.headParts = {
            part("Skyrim.esm|0EE880", "MarksMaleKhajiitScar00", PartType::kScar, kKhajiit, true),
            part("Skyrim.esm|0EE881", "MarksMaleKhajiitScar01", PartType::kScar, kKhajiit, false),
            part("Skyrim.esm|0F390D", "MarksMaleKhajiitScars01", PartType::kScar, kKhajiit, false),
            part("Skyrim.esm|0E8200", "HumanBeard00NoBeard", PartType::kFacialHair, kNord, true),
            part("Skyrim.esm|0E8201", "HumanBeardFull", PartType::kFacialHair, kNord, false),
        };
        for (const auto& [id, edid] : { std::pair{ kKhajiit, "KhajiitRace" }, std::pair{ kNord, "NordRace" } }) {
            RaceEntry race;
            race.formIdentifier = id;
            race.editorID       = edid;
            race.name           = edid;
            race.playable       = true;
            catalog.races.push_back(std::move(race));
        }
        const auto man = [](const char* a_race, const char* a_id, const char* a_edid, PartType a_type) {
            ActorFace actor;
            actor.raceIdentifier = a_race;
            actor.female         = false;
            actor.weight         = 50.0;
            actor.headParts      = { { a_id, a_edid, static_cast<int>(a_type) } };
            return actor;
        };
        const auto fromDescriptionHas = [](const ResolvedFace& a_face, const char* a_slot) {
            return std::any_of(a_face.notes.begin(), a_face.notes.end(), [&](const std::string& a_note) {
                return a_note.rfind("from the description: ", 0) == 0 &&
                       a_note.find(a_slot) != std::string::npos;
            });
        };
        const char* kShowScar  = R"({"parts":{"scar":{"show":true}}})";
        const char* kShowBeard = R"({"parts":{"facial_hair":{"show":true}}})";

        // Khajiit man wearing the blank Scar00: a scar with a mesh comes in.
        const auto blankScar = Generate(kShowScar,
            man(kKhajiit, "Skyrim.esm|0EE880", "MarksMaleKhajiitScar00", PartType::kScar), catalog);
        const auto* scar = PartInSlot(blankScar, "scar");
        Check(scar && scar->editorID == "MarksMaleKhajiitScar01" && scar->source == "asked-to-show",
            "Khajiit man with Scar00: show -> MarksMaleKhajiitScar01 (asked-to-show)");
        Check(!HasPart(blankScar, "Skyrim.esm|0EE880"), "... and the blank Scar00 is gone");
        Check(fromDescriptionHas(blankScar, "scar"), "... and 'from the description' counts the scar");

        // Khajiit man already wearing a scar that shows: it stays.
        for (const auto& [id, edid] : { std::pair{ "Skyrim.esm|0EE881", "MarksMaleKhajiitScar01" },
                 std::pair{ "Skyrim.esm|0F390D", "MarksMaleKhajiitScars01" } }) {
            const auto own = Generate(kShowScar, man(kKhajiit, id, edid, PartType::kScar), catalog);
            const auto* kept = PartInSlot(own, "scar");
            Check(kept && kept->editorID == edid && own.headParts.size() == 1,
                std::string("Khajiit man with ") + edid + ": show -> his scar stays");
            Check(HasNote(own.notes, std::string("parts.scar: your character's ") + edid + " already shows"),
                std::string("... with a note that says so (") + edid + ")");
            Check(fromDescriptionHas(own, "scar"), "... and 'from the description' counts the scar");
        }
        // With Next pressed (pick 1) the resolver's list decides, not the character's.
        const auto next = Generate(R"({"parts":{"scar":{"show":true,"pick":1}}})",
            man(kKhajiit, "Skyrim.esm|0EE881", "MarksMaleKhajiitScar01", PartType::kScar), catalog);
        Check(PartInSlot(next, "scar") && PartInSlot(next, "scar")->editorID == "MarksMaleKhajiitScars01",
            "Khajiit man with Scar01, pick 1: the part changes to Scars01");

        // Nord man wearing the blank beard: a beard with a mesh comes in.
        const auto beard = Generate(kShowBeard,
            man(kNord, "Skyrim.esm|0E8200", "HumanBeard00NoBeard", PartType::kFacialHair), catalog);
        Check(PartInSlot(beard, "facial_hair") &&
                  PartInSlot(beard, "facial_hair")->editorID == "HumanBeardFull" &&
                  !HasPart(beard, "Skyrim.esm|0E8200"),
            "Nord man with HumanBeard00NoBeard: show -> HumanBeardFull");

        // No show in the spec: the result of before (the character's stays).
        const auto none = Generate(R"({"colors":{"skin":"#808080"}})",
            man(kKhajiit, "Skyrim.esm|0EE880", "MarksMaleKhajiitScar00", PartType::kScar), catalog);
        Check(PartInSlot(none, "scar") && PartInSlot(none, "scar")->source == "kept" &&
                  PartInSlot(none, "scar")->editorID == "MarksMaleKhajiitScar00",
            "no show: the character's Scar00 is kept, as before");
    }

    // K10r (D134): Next on a part asked to show, end to end - spec ->
    // resolver -> KeepCurrent -> applier payload -> sections and the Next
    // plan, as Api.cpp runs them. No PartChoice is written by hand.
    struct Answer
    {
        Json payload;
        Json headSection;  // sections[].parts of the "parts" section
        std::vector<Likeness::Api::PartChoice> parts;
    };

    Answer Answered(const ResolvedFace& a_face)
    {
        Answer answer;
        answer.payload       = Likeness::ResultPayload::FromFace(a_face, {}, {});
        answer.payload["ok"] = true;
        for (const auto& section : Likeness::Api::SectionsFromPayload(answer.payload, "test")) {
            if (section.value("key", std::string()) == "parts") {
                answer.headSection = section["parts"];
            }
        }
        answer.parts = Likeness::Api::PartChoicesFromPayload(answer.payload);
        return answer;
    }

    const Json* SectionPart(const Answer& a_answer, const std::string& a_slot)
    {
        for (const auto& part : a_answer.headSection) {
            if (part.value("slot", std::string()) == a_slot) {
                return &part;
            }
        }
        return nullptr;
    }

    void TestShowNextEndToEnd()
    {
        std::cout << "[5d] show sign: Next walks the parts that show (K10r, D134)\n";
        constexpr const char* kKhajiit = "Skyrim.esm|013745";
        const auto part = [](const char* a_id, const char* a_edid, bool a_meshless) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.type           = PartType::kScar;
            entry.playable       = true;
            entry.male           = true;
            entry.validRaceIds   = { kKhajiit };
            entry.meshless       = a_meshless;
            return entry;
        };
        const auto catalogWith = [&](bool a_twoScars) {
            Catalog catalog;
            catalog.headParts = {
                part("Skyrim.esm|0EE880", "MarksMaleKhajiitScar00", true),
                part("Skyrim.esm|0EE881", "MarksMaleKhajiitScar01", false),
            };
            if (a_twoScars) {
                catalog.headParts.push_back(part("Skyrim.esm|0F390D", "MarksMaleKhajiitScars01", false));
            }
            RaceEntry race;
            race.formIdentifier = kKhajiit;
            race.editorID       = "KhajiitRace";
            race.name           = "KhajiitRace";
            race.playable       = true;
            catalog.races.push_back(std::move(race));
            return catalog;
        };
        const auto man = [&](const char* a_id, const char* a_edid) {
            ActorFace actor;
            actor.raceIdentifier = kKhajiit;
            actor.female         = false;
            actor.weight         = 50.0;
            actor.headParts      = { { a_id, a_edid, static_cast<int>(PartType::kScar) } };
            return actor;
        };

        // Two scars that show, the man wearing the blank Scar00.
        const auto two   = catalogWith(true);
        const auto actor = man("Skyrim.esm|0EE880", "MarksMaleKhajiitScar00");
        std::string spec = R"({"spec":1,"parts":{"scar":{"show":true}}})";
        auto answer = Answered(Generate(spec, actor, two));
        const auto* scar = SectionPart(answer, "scar");
        Check(scar && scar->value("source", std::string()) == "asked-to-show" &&
                  scar->value("hasNext", false) && scar->value("candidates", 0) == 2,
            "two scars that show: hasNext true, candidates 2");
        Check(answer.payload["parts"].size() == 1 &&
                  answer.payload["parts"][0]["candidates"].size() == 2,
            "... and the payload lists both, score 0 included");

        // Next until it comes back: one editorID per click, never the blank.
        std::vector<std::string> seen{ scar ? scar->value("editorID", std::string()) : std::string() };
        bool everyPlanOk = true;
        bool showKept    = true;
        for (int click = 0; click < 2; ++click) {
            const auto plan = Likeness::Api::PlanNext(spec, answer.parts, "scar");
            if (!plan.why.empty()) {
                everyPlanOk = false;
                break;
            }
            if (click == 0) {
                Check(plan.pick == 1, "first click: pick = (chosen 0 + 1) mod 2 = 1");
            }
            spec = plan.specJson;
            showKept = showKept && Json::parse(spec)["parts"]["scar"].value("show", false);
            answer = Answered(Generate(spec, actor, two));
            const auto* now = SectionPart(answer, "scar");
            seen.push_back(now ? now->value("editorID", std::string()) : std::string());
        }
        Check(everyPlanOk, "Next is planned on every click (no 'no next')");
        Check(seen.size() == 3 && seen[0] == "MarksMaleKhajiitScar01" &&
                  seen[1] == "MarksMaleKhajiitScars01" && seen[2] == seen[0],
            "Next: Scar01 -> Scars01 -> back to Scar01");
        Check(std::none_of(seen.begin(), seen.end(),
                  [](const std::string& a_edid) { return a_edid == "MarksMaleKhajiitScar00"; }),
            "... no click lands on the blank Scar00");
        Check(showKept, "... and show:true stays in the spec");

        // The man's own scar is in the list: it stays and chosen points at it.
        const auto own = Answered(Generate(R"({"spec":1,"parts":{"scar":{"show":true}}})",
            man("Skyrim.esm|0F390D", "MarksMaleKhajiitScars01"), two));
        const auto* kept = SectionPart(own, "scar");
        Check(kept && kept->value("editorID", std::string()) == "MarksMaleKhajiitScars01" &&
                  kept->value("chosen", -1) == 1 && kept->value("hasNext", false),
            "own Scars01 kept: chosen 1 of 2, hasNext true");
        const auto ownPlan = Likeness::Api::PlanNext(R"({"spec":1,"parts":{"scar":{"show":true}}})",
            own.parts, "scar");
        Check(ownPlan.why.empty() && ownPlan.pick == 0, "... Next from it: pick 0 (wraps)");

        // One scar that shows: nothing to cycle.
        const auto one = Answered(Generate(R"({"spec":1,"parts":{"scar":{"show":true}}})",
            actor, catalogWith(false)));
        const auto* single = SectionPart(one, "scar");
        Check(single && single->value("editorID", std::string()) == "MarksMaleKhajiitScar01" &&
                  !single->value("hasNext", true) && single->value("candidates", 0) == 1,
            "one scar that shows: hasNext false, candidates 1");

        // Hair by keyword: candidates of score 0 stay out of the count.
        const auto catalog = TestCatalog();
        const auto hairFace = Generate(R"({"parts":{"hair":{"keywords":["wavy"]}}})",
            TestActor(), catalog);
        const auto* hair = PartInSlot(hairFace, "hair");
        const auto scored = hair ? std::count_if(hair->candidates.begin(), hair->candidates.end(),
                                       [](const auto& a_c) { return a_c.score > 0; })
                                 : 0;
        const bool hasZero = hair && std::any_of(hair->candidates.begin(), hair->candidates.end(),
                                         [](const auto& a_c) { return a_c.score <= 0; });
        if (hair) {
            std::cout << "  hair: " << hair->editorID << " (" << hair->source << "), candidates:";
            for (const auto& candidate : hair->candidates) {
                std::cout << " " << candidate.editorID << "=" << candidate.score;
            }
            std::cout << "\n";
        }
        const auto hairAnswer = Answered(hairFace);
        const auto* hairPart  = SectionPart(hairAnswer, "hair");
        Check(hair && hair->source == "keyword-match" && hasZero,
            "hair 'wavy': keyword-match with a score-0 candidate in the resolver's list");
        Check(hairPart && hairPart->value("candidates", -1) == static_cast<int>(scored),
            "... the payload counts only the ones that scored, as before");
    }

    ResolvedFace GenerateWith(const std::string& a_specText, const ActorFace& a_actor,
        const Catalog& a_catalog, const std::vector<CustomSlider>& a_described)
    {
        const auto described = Spec::Parse(Json::parse(a_specText));
        std::vector<std::string> notes;
        const auto filled = FillIdentity(described, a_actor, a_catalog, notes);
        auto face = Likeness::Resolver::Resolve(filled, a_catalog, nullptr);
        for (const auto& slider : a_described) {
            Likeness::Resolver::ResolvedCustomMorph morph;
            morph.slider = slider.name;
            morph.value  = slider.value;
            morph.origin = "pack:test";
            face.customMorphs.push_back(std::move(morph));
        }
        face.notes.insert(face.notes.begin(), notes.begin(), notes.end());
        return Merge(described, face, a_actor, a_catalog);
    }

    const Likeness::Resolver::ResolvedCustomMorph* SliderNamed(
        const ResolvedFace& a_face, const std::string& a_name)
    {
        const auto it = std::find_if(a_face.customMorphs.begin(), a_face.customMorphs.end(),
            [&](const auto& a_morph) { return a_morph.slider == a_name; });
        return it != a_face.customMorphs.end() ? &*it : nullptr;
    }

    ActorFace ActorWithSliders()
    {
        auto actor = TestActor();
        actor.customSliders = std::vector<CustomSlider>{
            { "EFM_Brow_Angle", 0.5 }, { "CME_MouthWidth", -0.3 }, { "EFM_Eye_Size", 1.2 } };
        return actor;
    }

    void TestExtendedSliders()
    {
        std::cout << "[7] extended sliders: kept, moved, not read\n";
        const auto catalog = TestCatalog();
        const char* hairOnly = R"({"parts":{"hair":{"keywords":["wavy"]}}})";

        // Kept: the description moves none of them.
        const auto kept = GenerateWith(hairOnly, ActorWithSliders(), catalog, {});
        Check(kept.customMorphs.size() == 3, "the three sliders of the character stay");
        const auto* brow = SliderNamed(kept, "EFM_Brow_Angle");
        Check(brow && brow->value == 0.5 && brow->origin == "character" && !brow->estimated &&
                  !brow->atLimit,
            "a kept slider keeps its value and is marked as the character's");
        Check(kept.customMorphs[0].slider == "EFM_Brow_Angle" && kept.customMorphs[2].slider == "EFM_Eye_Size",
            "kept sliders keep the order of the character's preset");
        const auto keptNote = NoteStarting(kept.notes, "kept from your character: ");
        Check(keptNote.find("3 extended sliders") != std::string::npos,
            "the kept note counts the three: " + keptNote);
        Check(!HasNote(kept.notes, "extended sliders: your character's were not read"),
            "no 'not read' note when they were read");
        Check(NoteStarting(kept.notes, "from the description: ") == "from the description: hair",
            "the description moved none of them");

        // Moved: a described slider wins, the others stay; names compare
        // ignoring case.
        auto lower = ActorWithSliders();
        (*lower.customSliders)[1].name = "cme_mouthwidth";
        const auto moved = GenerateWith(hairOnly, lower, catalog, { { "CME_MouthWidth", 0.9 } });
        Check(moved.customMorphs.size() == 3, "one described and two kept: three in all");
        const auto* mouth = SliderNamed(moved, "CME_MouthWidth");
        Check(mouth && mouth->value == 0.9 && mouth->origin == "pack:test",
            "the described value wins over the character's");
        Check(SliderNamed(moved, "cme_mouthwidth") == nullptr, "the character's duplicate is not added");
        const auto movedKept = NoteStarting(moved.notes, "kept from your character: ");
        Check(movedKept.find("2 extended sliders") != std::string::npos,
            "the kept note counts the two that stayed: " + movedKept);
        Check(NoteStarting(moved.notes, "from the description: ").find("1 extended sliders") !=
                  std::string::npos,
            "the description note counts the one it moved");

        // Not read: as before the sliders were read - the described ones
        // only - and the note says so.
        const auto unread = GenerateWith(hairOnly, TestActor(), catalog, { { "CME_MouthWidth", 0.9 } });
        Check(unread.customMorphs.size() == 1 && unread.customMorphs[0].slider == "CME_MouthWidth",
            "not read: only the described slider is in the face");
        Check(HasNote(unread.notes, "extended sliders: your character's were not read"),
            "not read: the note says so");
        Check(NoteStarting(unread.notes, "kept from your character: ").find("extended") == std::string::npos,
            "not read: the kept note names no extended slider");

        // Read, and the character has none.
        auto none = TestActor();
        none.customSliders = std::vector<CustomSlider>{};
        const auto empty = GenerateWith(hairOnly, none, catalog, {});
        Check(empty.customMorphs.empty(), "a character with no extended sliders: none in the face");
        Check(!HasNote(empty.notes, "extended sliders: your character's were not read"),
            "and no 'not read' note: it was read");

        // Random (base new): the new face does not zero the character's
        // sliders the spec leaves alone; the described ones still win.
        const auto fresh = GenerateWith(R"({"base":"new","identity":{"sex":"female"}})",
            ActorWithSliders(), catalog, { { "EFM_Eye_Size", -0.4 } });
        Check(fresh.customMorphs.size() == 3, "base new: one described and two of the character's");
        const auto* eye = SliderNamed(fresh, "EFM_Eye_Size");
        Check(eye && eye->value == -0.4, "base new: the described slider wins");
        const auto* freshBrow = SliderNamed(fresh, "EFM_Brow_Angle");
        Check(freshBrow && freshBrow->value == 0.5, "base new: the undescribed one is the character's");
        Check(NoteStarting(fresh.notes, "kept from your character: ").find("2 extended sliders") !=
                  std::string::npos,
            "base new: the kept note counts them");
        Check(HasNote(fresh.notes, "base new"), "base new: its note is still first");
        const auto freshUnread = GenerateWith(R"({"base":"new","identity":{"sex":"female"}})",
            TestActor(), catalog, {});
        Check(HasNote(freshUnread.notes, "extended sliders: your character's were not read"),
            "base new, not read: the note says so");

        // Another sex: nothing of the character stays, the sliders neither.
        const auto male = GenerateWith(R"({"identity":{"sex":"male"}})", ActorWithSliders(), catalog, {});
        Check(male.customMorphs.empty(), "another sex: no slider of the character stays");
        const auto maleNew = GenerateWith(R"({"base":"new","identity":{"sex":"male"}})",
            ActorWithSliders(), catalog, {});
        Check(maleNew.customMorphs.empty(), "base new and another sex: no slider stays either");
    }

    void TestParseCustomSliders()
    {
        std::cout << "[8] reading the sliders out of a RaceMenu preset\n";
        using Likeness::KeepCurrent::ParseCustomSliders;

        const auto two = ParseCustomSliders(
            R"({"morphs":{"custom":[{"name":"EFM_Brow_Angle","value":-0.27},)"
            R"({"name":"CME_MouthWidth","value":3}],"sculpt":null}})");
        Check(two.ok && two.sliders.size() == 2 && two.sliders[0].name == "EFM_Brow_Angle" &&
                  two.sliders[0].value == -0.27 && two.sliders[1].value == 3.0,
            "an array reads as name/value pairs, in order");
        const auto nul = ParseCustomSliders(R"({"morphs":{"custom":null}})");
        Check(nul.ok && nul.sliders.empty(), "custom null: read, the character has none");
        const auto noKey = ParseCustomSliders(R"({"morphs":{"sculpt":null}})");
        Check(!noKey.ok && !noKey.why.empty(), "no custom key: not read, with a reason");
        const auto noMorphs = ParseCustomSliders(R"({"version":{}})");
        Check(!noMorphs.ok && !noMorphs.why.empty(), "no morphs section: not read");
        const auto notJson = ParseCustomSliders("not json at all");
        Check(!notJson.ok && !notJson.why.empty(), "text that is not JSON: not read");
        const auto empty = ParseCustomSliders("");
        Check(!empty.ok, "empty text: not read");
        const auto wrongType = ParseCustomSliders(R"({"morphs":{"custom":{"a":1}}})");
        Check(!wrongType.ok, "custom that is neither null nor an array: not read");
        const auto badEntry = ParseCustomSliders(
            R"({"morphs":{"custom":[{"name":"A","value":1},{"name":"B"}]}})");
        Check(!badEntry.ok && badEntry.sliders.empty(),
            "an entry without a value: not read, and nothing half-read is kept");
        const auto stringValue = ParseCustomSliders(
            R"({"morphs":{"custom":[{"name":"A","value":"1"}]}})");
        Check(!stringValue.ok, "a value that is not a number: not read");

        // The real files RaceMenu wrote (fixtures are outside git, D063).
        const auto readFile = [](const char* a_path) {
            std::ifstream in(a_path, std::ios::binary);
            std::ostringstream text;
            text << in.rdbuf();
            return in ? text.str() : std::string();
        };
        const auto riley = readFile("tests/fixtures/Riley.jslot");
        if (riley.empty()) {
            std::cout << "  SKIP  tests/fixtures/Riley.jslot not found (run from plugin-skse; the "
                         "real files are outside git)\n";
        } else {
            const auto read = ParseCustomSliders(riley);
            Check(read.ok && read.sliders.size() == 63, "Riley.jslot (RaceMenu's own): 63 sliders read");
            Check(read.ok && !read.sliders.empty() && read.sliders[0].name == "EFM_Brow_Angle" &&
                      read.sliders[0].value == -0.27,
                "Riley.jslot: the first is EFM_Brow_Angle -0.27");
        }
        const auto nord = readFile("tests/fixtures/Nord Female 3.jslot");
        if (nord.empty()) {
            std::cout << "  SKIP  tests/fixtures/Nord Female 3.jslot not found\n";
        } else {
            const auto read = ParseCustomSliders(nord);
            Check(read.ok && read.sliders.empty(), "Nord Female 3.jslot (custom null): read, none");
        }
    }

    void TestSlidersRoundTrip()
    {
        std::cout << "[9] merged preset with kept sliders: .jslot round-trip\n";
        const auto catalog = TestCatalog();
        const auto face = GenerateWith(R"({"parts":{"hair":{"keywords":["wavy"]}}})",
            ActorWithSliders(), catalog, { { "CME_MouthWidth", 0.9 } });
        const auto preset = Likeness::Jslot::BuildPreset(Likeness::Resolver::ToWriterChoices(face));
        const auto text   = preset.ToText();
        const auto tree   = Json::parse(text);
        const auto again  = Likeness::Jslot::Preset::Parse(tree).Serialize();
        Check(again == tree, "parse(ToText) re-serializes to the same tree (MATCH)");
        Check(Likeness::Jslot::Preset::Parse(again).Serialize() == again, "second pass is stable");
        const auto& custom = tree["morphs"]["custom"];
        Check(custom.is_array() && custom.size() == 3, "morphs.custom carries the three sliders");
        Check(custom.is_array() && custom.size() == 3 && custom[0]["name"] == "CME_MouthWidth" &&
                  custom[0]["value"] == 0.9 && custom[1]["name"] == "EFM_Brow_Angle" &&
                  custom[1]["value"] == 0.5 && custom[2]["name"] == "EFM_Eye_Size",
            "each entry is {name, value}: the described first, then the character's");

        // What the writer wrote reads back through the reader that fed it.
        const auto back = Likeness::KeepCurrent::ParseCustomSliders(text);
        Check(back.ok && back.sliders.size() == 3 && back.sliders[1].name == "EFM_Brow_Angle" &&
                  back.sliders[1].value == 0.5,
            "the file reads back to the same sliders");

        // No sliders at all stays the attested null.
        const auto bare = GenerateWith(R"({"colors":{"skin":"#808080"}})", TestActor(), catalog, {});
        const auto bareText = Likeness::Jslot::BuildPreset(Likeness::Resolver::ToWriterChoices(bare)).ToText();
        Check(Json::parse(bareText)["morphs"]["custom"].is_null(), "no sliders: morphs.custom stays null");
    }
}

int main()
{
    TestIdentity();
    TestMergeKeepsWhatIsNotDescribed();
    TestDescribedTintsAndMorphs();
    TestKeepsNothing();
    TestRoundTrip();
    TestExtraPartsLeaveWithTheirPart();
    TestRemoveSign();
    TestShowSign();
    TestShowNextEndToEnd();
    TestExtendedSliders();
    TestParseCustomSliders();
    TestSlidersRoundTrip();
    TestComplexionFromAge();
    if (g_failures == 0) {
        std::cout << "ALL PASS (" << g_checks << "/" << g_checks << " checks)\n";
        return 0;
    }
    std::cout << g_failures << " FAILED of " << g_checks << " checks\n";
    return 1;
}
