#pragma once

// "What the description does not cite stays as it is on the character."
//
// The resolver builds a whole face from the spec and the race defaults. This
// module puts the character back into it: before the resolver, the identity
// the spec leaves out (sex, race, weight) comes from the character; after it,
// every head part, color, tint layer and vanilla morph the spec did not
// describe is the character's own, and only what the spec describes comes
// from the resolver. A spec with "base": "new" (what Random emits) keeps the
// old behavior for the face - a new one - but still not the weight.
//
// RaceMenu's extended sliders (morphs.custom) are kept too, but they come by
// another road: no call reads their values (the SKEE interface the plugin
// links has no FaceMorph part), so the runtime asks RaceMenu to write the
// character into a temporary preset and reads the sliders from the file
// (Core/ActorSliders). ParseCustomSliders turns that file into the list; an
// ActorFace without it (customSliders unset) keeps none and the preset gets
// only the described sliders, as it did before.
//
// Pure logic, no engine includes - compiles in the offline test harness. The
// runtime side that fills ActorFace from the player is
// Core/PresetExport::ReadPlayerFace.

#include "AttrSpec.h"
#include "CatalogModel.h"
#include "Resolver.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Likeness::KeepCurrent
{
    struct ActorPart
    {
        std::string formIdentifier;
        std::string editorID;
        int         type{ -1 };  // BGSHeadPart::HeadPartType value (CatalogModel::PartType)
    };

    struct ActorTint
    {
        std::int64_t  index{ 0 };  // position in the player's tint list
        std::string   texture;
        std::uint32_t colorARGB{ 0 };
        int           type{ -1 };  // TintMask::Type value
    };

    // One extended slider of the character: the slider name (the ini key,
    // what a .jslot's morphs.custom carries) and its value.
    struct CustomSlider
    {
        std::string name;
        double      value{ 0.0 };
    };

    // What reading the sliders out of a RaceMenu preset gave.
    struct SliderRead
    {
        bool                      ok{ false };
        std::vector<CustomSlider> sliders;  // empty with ok: the character has none
        std::string               why;      // when not ok
    };

    // The extended sliders of a preset file's text (morphs.custom). "custom":
    // null is a character with none (real files carry it); a missing key, a
    // text that is not a preset or a malformed entry is not ok - the caller
    // goes on as if nothing was read.
    [[nodiscard]] SliderRead ParseCustomSliders(const std::string& a_presetText);

    // The character's chargen state, as the engine holds it.
    struct ActorFace
    {
        std::string raceIdentifier;  // "Plugin.esm|XXXXXX"
        bool        female{ false };
        double      weight{ 50.0 };

        std::vector<ActorPart>       headParts;
        std::optional<std::uint32_t> hairColorRGB;
        std::optional<std::string>   hairColorIdentifier;
        std::optional<std::string>   headTextureIdentifier;
        std::vector<float>           morphs;   // 19 entries, or empty when unread
        std::vector<std::uint32_t>   presets;  // 4 entries, or empty when unread
        std::vector<ActorTint>       tints;

        // morphs.custom of the character, read from a temporary RaceMenu
        // preset. Unset = not read (the read failed or was not asked for).
        std::optional<std::vector<CustomSlider>> customSliders;
    };

    // Before the resolver. Returns a_spec with identity.sex, identity.race and
    // identity.weight filled from the character where the spec has none, and
    // one note per filled field ("sex from your character: male"). A spec
    // value always wins. The race is filled only when the character's race is
    // a playable race of the catalog.
    [[nodiscard]] AttrSpec::Spec FillIdentity(
        const AttrSpec::Spec&        a_spec,
        const ActorFace&             a_actor,
        const CatalogModel::Catalog& a_catalog,
        std::vector<std::string>&    a_notes);

    // After the resolver. a_spec is the spec as described (BEFORE
    // FillIdentity), so "described" means what the player asked for. Returns
    // a_face with everything the spec did not describe replaced by the
    // character's own, and two notes: what was kept and what was generated.
    // Kept head parts carry source "kept".
    //
    // Nothing of the face is kept when the resolved race or sex differs from
    // the character's (head parts, tints and morphs belong to one race and
    // sex), or when the spec says "base": "new".
    [[nodiscard]] Resolver::ResolvedFace Merge(
        const AttrSpec::Spec&         a_spec,
        const Resolver::ResolvedFace& a_face,
        const ActorFace&              a_actor,
        const CatalogModel::Catalog&  a_catalog);

    // The spec category a tint layer of the character belongs to, from its
    // engine type and texture - the same rule the resolver uses to pick one:
    // a texture with "freckle" in its path is freckles whatever its type;
    // type 0 and type 7 are warpaint. Empty for layers no spec field
    // addresses (frown lines, nose, chin...), which are always kept.
    [[nodiscard]] std::string TintCategory(int a_type, const std::string& a_texture);
}
