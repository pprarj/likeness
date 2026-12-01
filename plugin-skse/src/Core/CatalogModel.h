#pragma once

// Pure-logic model of the installed-content catalog, as the resolver sees it.
//
// Two ways to populate: LoadFromDumpJson (the Fase 1 dump format written by
// Core/Catalog.cpp - see D006) or by hand in unit tests.
// No engine includes: this file compiles in the offline test harness.

#include "MorphTargets.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::CatalogModel
{
    using Json = nlohmann::json;

    // Values mirror RE::BGSHeadPart::HeadPartType (BGSHeadPart.h:33-44).
    enum class PartType : std::int32_t
    {
        kMisc = 0,
        kFace = 1,
        kEyes = 2,
        kHair = 3,
        kFacialHair = 4,
        kScar = 5,
        kEyebrows = 6,
        kUnknown = -1
    };

    [[nodiscard]] PartType    PartTypeFromName(const std::string& a_name);
    [[nodiscard]] const char* PartTypeName(PartType a_type);

    struct HeadPartEntry
    {
        std::string formIdentifier;  // "Plugin.esm|XXXXXX"
        std::string editorID;
        std::string name;
        PartType    type{ PartType::kUnknown };
        bool        playable{ false };
        bool        extraPart{ false };
        bool        male{ false };
        bool        female{ false };

        // The parts this one pulls in (BGSHeadPart::extraParts): a hair's
        // hairline, its physics colliders. Identifiers, not pointers, so the
        // offline suites can build them. Runtime builder only; empty = none
        // or unknown.
        std::vector<std::string> extraPartIds;

        // Race identifiers from the part's RNAM form list. Populated only by
        // the runtime builder (LiveCatalog) - the Fase 1 dump does not carry
        // RNAM (D009.6). Empty = unrestricted or unknown; used by the
        // applier's race-validity warning pass, never as a hard filter.
        std::vector<std::string> validRaceIds;

        // The part's chargen .tri path (MODL of its chargen morph, relative to
        // Meshes\). Runtime builder only; empty = unknown. Key into
        // Catalog::morphIndex after MorphTargets::NormalizePath.
        std::string chargenTri;

        // K10n (D126): true only when the source KNOWS the part has no mesh
        // (its MODL path is empty), so it puts nothing on the face. That is
        // how the vanilla Khajiit and Argonian "show nothing" scars
        // (Marks*KhajiitScar00, Marks*ArgonianScar00) are told apart: their
        // names carry no "no". False = has a mesh, or unknown.
        bool meshless{ false };
    };

    struct ColorEntry
    {
        std::string   formIdentifier;
        std::string   name;
        std::uint32_t rgb{ 0 };  // 0xRRGGBB
        bool          playable{ false };
    };

    struct TintEntry
    {
        std::int64_t  tini{ 0 };      // the race-record TINI index (informative)
        std::string   typeName;       // "SkinTone", "LipColor", "Paint", ...
        std::string   texture;
        std::uint32_t defaultRGB{ 0 };
    };

    // K10h (D109): one entry of the race's face texture set list for one sex
    // (TESRace::FaceRelatedData::faceDetailsTextureSets, FTSM/FTSF) - what
    // RaceMenu shows as "Complexion" and the .jslot stores in headTexture.
    // BGSTextureSet has no runtime editorID (Catalog.cpp header), so the set
    // is told apart by its detail map (TX04, the kHeight slot), whose file
    // name carries the same token the editorID does (FemaleHeadDetail_Age50).
    struct FaceTextureEntry
    {
        std::string formIdentifier;  // "Plugin.esm|XXXXXX"
        std::string detailMap;       // TX04 path as the record has it; may be empty
    };

    struct RaceSexData
    {
        // Declaration order preserved: the .jslot tintInfo index is the
        // POSITION in this list (confirmed against the T005 export, see
        // the attribute spec 2.7 and verification item V015).
        std::vector<TintEntry>   tints;
        std::vector<std::string> hairColorIds;        // CLFM formIdentifiers
        std::vector<std::string> defaultHeadPartIds;  // the race's default parts

        // RaceMenu extended face slider names installed for this race+sex
        // (the names morphs.custom carries in a .jslot). Populated by the
        // runtime builder from facegenmorphs slider inis, or from the dump's
        // "extendedSliders" arrays; empty on older dumps. Sorted, unique.
        // The resolver NEVER emits a custom morph whose name is not here.
        std::vector<std::string> extendedSliders;

        // Slider name -> the morph names its ini line lists. Runtime builder
        // only (the dump does not carry it); empty = no filtering by .tri.
        std::map<std::string, std::vector<std::string>> sliderMorphs;

        // K10h (D109): the Complexion list in the race's declaration order.
        // Runtime builder, or the dump's "faceTextures" array; empty = unknown,
        // and no age or freckle word can choose a complexion.
        std::vector<FaceTextureEntry> faceTextures;

        [[nodiscard]] bool HasExtendedSlider(const std::string& a_name) const;
    };

    struct RaceEntry
    {
        std::string formIdentifier;
        std::string editorID;
        std::string name;
        bool        playable{ false };
        RaceSexData male;
        RaceSexData female;
    };

    struct Catalog
    {
        std::vector<HeadPartEntry> headParts;
        std::vector<ColorEntry>    colors;
        std::vector<RaceEntry>     races;

        // Which extension .tri files fit which chargen .tri (see
        // MorphTargets.h). Runtime builder only; empty = nothing is filtered.
        MorphTargets::Index morphIndex;

        [[nodiscard]] const HeadPartEntry* FindHeadPart(const std::string& a_formIdentifier) const;
        [[nodiscard]] const ColorEntry*    FindColor(const std::string& a_formIdentifier) const;
    };

    // Parses the Fase 1 dump (Likeness_Catalog.json). Entries whose source
    // file is unknown are skipped (no resolvable identifier). Throws
    // Json::exception on malformed input.
    [[nodiscard]] Catalog LoadFromDumpJson(const Json& a_dump);
}
