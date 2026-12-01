#pragma once

// Deterministic resolver: attribute spec + installed catalog -> concrete
// choices. No AI, no randomness, no dependence on catalog input order.
// Contract: the attribute spec. Pure logic, no engine includes.
//
// Nothing is ever invented: a request the catalog cannot satisfy comes back
// in `unresolved` with a reason (lesson L1 / SPEC Fase 4 fallback policy).

#include "AttrSpec.h"
#include "CatalogModel.h"
#include "HairBank.h"
#include "HairLength.h"
#include "Jslot.h"
#include "Packs.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Likeness::Resolver
{
    // One ranked candidate for a slot (K5 E5): what the picker saw, best first.
    struct PartCandidate
    {
        std::string formIdentifier;
        std::string editorID;
        int         score{ 0 };  // keyword hits plus the hair length bonus

        // Appended (K10j): for a hair picked under a length request, what
        // Core/HairLength says of it ("long (table, zmin 95.2)"). Log only.
        std::string length;
    };

    // How many ranked candidates a keyword-matched part carries.
    inline constexpr std::size_t kPartCandidateCount = 5;

    struct ResolvedPart
    {
        std::string slot;    // "face", "mouth", "eyes", "hair", "brows", "scar", "facial_hair", "extra"
        std::string formIdentifier;
        std::string editorID;
        std::string source;  // "keyword-match" | "race-default" | "blank" (K10b) |
                             // "asked-to-show" (K10q, D133)

        // Appended (K5 E5): for "keyword-match" the best kPartCandidateCount
        // eligible parts with their scores; the first one IS the chosen part.
        // Empty for "race-default". Data for the backlog B3 ("next match").
        std::vector<PartCandidate> candidates;

        // Appended (K7 E3): the index into `candidates` of the chosen part -
        // 0 unless the spec's parts.<slot>.pick moved it.
        int chosenIndex{ 0 };
    };

    struct ResolvedTint
    {
        std::int64_t  index{ 0 };  // position in the race's declaration-order tint list
        std::string   texture;
        std::uint32_t colorARGB{ 0 };
        std::string   category;   // spec category that produced this layer
    };

    struct UnresolvedItem
    {
        std::string attribute;
        std::string reason;
    };

    // A RaceMenu extended-slider value (goes to the .jslot's morphs.custom).
    struct ResolvedCustomMorph
    {
        std::string slider;  // slider ini key, e.g. "CME_MouthWidth"
        double      value{ 0.0 };

        // Marks (K5 E4), appended so aggregate initialization of the two
        // fields above keeps working. Input for the panel's "estimated / at
        // limit" label (K7) and the interface's approx[] (K6); nothing reads
        // them yet.
        std::string origin;            // "pack:<name>" | "token" | "table"
        bool        estimated{ false };  // origin is "token": a guess about the name
        bool        atLimit{ false };    // the sum before saturation passed the limit
    };

    struct ResolvedFace
    {
        std::string raceIdentifier;
        std::string raceEditorID;
        bool        female{ true };
        double      weight{ 50.0 };

        std::vector<ResolvedPart> headParts;

        // Index 18 (engine kUnk) carries FLT_MAX - the corpus convention
        // (every real .jslot has it; see the .jslot format notes 2.3).
        std::array<float, 19>         morphs{};
        std::array<std::uint32_t, 4>  presets{};

        // Extended sliders (morphs.custom) - only ever names present in the
        // catalog's extendedSliders for the resolved race+sex (a name that
        // is not installed is NEVER emitted; RaceMenu would store it as
        // inert dead data - skee64 PresetInterface/ApplyMorphs, D022).
        std::vector<ResolvedCustomMorph> customMorphs;

        std::optional<std::string>   hairColorIdentifier;
        std::optional<std::uint32_t> hairColorRGB;
        std::string                  hairColorName;

        std::vector<ResolvedTint> tints;

        std::vector<UnresolvedItem> unresolved;
        std::vector<std::string>    notes;

        // Appended (K9 rodada): which of the 19 vanilla morphs the spec set
        // (a descriptor row or an explicit axis). Core/KeepCurrent keeps the
        // character's value for every index left false.
        std::array<bool, 19> morphSet{};

        // Appended (K9 rodada): the head texture set (FTST) to write. Empty =
        // absent from the preset. Since K10h (D109) the resolver picks one
        // from the race's Complexion list when the spec names an age or
        // freckles; otherwise Core/KeepCurrent fills it from the character.
        std::optional<std::string> headTextureIdentifier;

        // Appended (K10b E1): the slots ("scar", "facial_hair") the
        // description asked to remove and the resolver filled with the
        // catalog's blank variant (a ResolvedPart whose source is "blank").
        std::vector<std::string> removed;

        // Appended (K10b E3): description words nothing matched, straight
        // from Spec::unmatched. Display only.
        std::vector<std::string> unmatched;
    };

    // K10h (D109): what a Complexion (race face texture set) looks like, read
    // from its detail map file name (TX04). Vanilla names, measured on the
    // DEV load order: BlankDetailmap (smooth), *Detail_Age50 (many
    // wrinkles), *Detail_Age40 and *Detail_Age40Rough (medium), *Detail_Rough
    // / Rough01 / Rough02 (few), *Detail_Frekles (freckles), KhajiitOld /
    // *HeadOld (old). Anything else is kUnknown and is never chosen.
    enum class ComplexionKind
    {
        kSmooth,
        kFew,
        kMedium,
        kMany,
        kFreckles,
        kUnknown
    };

    [[nodiscard]] ComplexionKind ClassifyComplexion(const std::string& a_detailMap);

    // K10q (D133): the slot's "show nothing" option (D128 rule: the whole
    // token "no"/"none" in the name, or no mesh). Core/KeepCurrent reads it
    // to tell whether the character's own scar or beard already shows.
    [[nodiscard]] bool IsBlankHeadPart(const CatalogModel::HeadPartEntry& a_part);

    // a_hairBank is the optional YPS hair length bank (the backlog B2,
    // runtime-read variant). nullptr or an empty bank = the exact behavior
    // this signature always had; a loaded bank lets length/style phrases in
    // parts.hair.keywords ("shoulder length", "very long", "mohawk"...)
    // filter and score hair candidates by their curated stage/category.
    //
    // K10j (D115): the length phrases also act without the bank. Each hair
    // is measured by the bank, else by the hair_length rows of a_packs, else
    // by its name (Core/HairLength); a length nothing installed serves comes
    // back in `unresolved` with the class.
    //
    // a_packs is the descriptor knowledge (Core/Packs.h, the backlog B6 layer
    // 2). nullptr = the runtime set loaded from Data/SKSE/Plugins/Likeness/
    // packs; an empty set = no descriptor is known and every one comes back
    // unresolved.
    [[nodiscard]] ResolvedFace Resolve(
        const AttrSpec::Spec&        a_spec,
        const CatalogModel::Catalog& a_catalog,
        const HairBank::Bank*        a_hairBank = nullptr,
        const Packs::PackSet*        a_packs    = nullptr);

    // Bridge to the Tier 1 writer: maps a resolved face onto the .jslot
    // writer's input (the .jslot format notes section 3). Pure, unit-tested.
    [[nodiscard]] Jslot::WriterChoices ToWriterChoices(const ResolvedFace& a_face);

    // Race-validity warning pass (D009.6): for every chosen head part whose
    // catalog entry carries RNAM data (validRaceIds non-empty), checks that
    // the resolved race is listed. Returns human-readable warnings; empty
    // validRaceIds produces none (ASSUMPTION: absent RNAM = unrestricted -
    // see verification item V016).
    [[nodiscard]] std::vector<std::string> RaceValidityWarnings(
        const ResolvedFace&          a_face,
        const CatalogModel::Catalog& a_catalog);

    // Design-content pools (the vocabulary packs, Resolver.cpp kNamedColors),
    // exposed read-only so other pure modules - namely
    // Core/RandomSpec - can sample from exactly what this resolver
    // understands instead of duplicating the literal tables. Deterministic,
    // fixed order (declaration order of the underlying tables).
    [[nodiscard]] std::vector<std::string> KnownDescriptorNames();
    [[nodiscard]] std::vector<std::string> KnownNamedColorNames();
    [[nodiscard]] std::vector<std::string> KnownSkinToneNames();
}
