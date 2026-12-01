#include "KeepCurrent.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <set>

namespace Likeness::KeepCurrent
{
    namespace
    {
        using CatalogModel::PartType;

        std::string Lower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
            return a_text;
        }

        // What the player reads in the note for a head part type. A part the
        // catalog flags as an extra (a hairline is kMisc, like the mouth) is
        // "extra", whatever its type.
        const char* PartLabel(int a_type, bool a_extra)
        {
            if (a_extra) {
                return "extra";
            }
            switch (static_cast<PartType>(a_type)) {
            case PartType::kFace: return "face";
            case PartType::kEyes: return "eyes";
            case PartType::kHair: return "hair";
            case PartType::kFacialHair: return "facial hair";
            case PartType::kScar: return "scar";
            case PartType::kEyebrows: return "brows";
            case PartType::kMisc: return "mouth";
            default: return "extra part";
            }
        }

        // Same slot names the resolver gives its parts (Resolver.cpp SlotName).
        const char* SlotName(int a_type, bool a_extra)
        {
            if (a_extra) {
                return "extra";
            }
            switch (static_cast<PartType>(a_type)) {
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

        std::string Join(const std::vector<std::string>& a_items)
        {
            std::string out;
            for (const auto& item : a_items) {
                out += (out.empty() ? "" : ", ") + item;
            }
            return out;
        }

        void AddOnce(std::vector<std::string>& a_list, const std::string& a_item)
        {
            if (std::find(a_list.begin(), a_list.end(), a_item) == a_list.end()) {
                a_list.push_back(a_item);
            }
        }

        // Every part a head part pulls in, its extras of extras included.
        void CollectExtras(const CatalogModel::Catalog& a_catalog,
            const std::string& a_identifier, std::set<std::string>& a_out)
        {
            const auto* entry = a_catalog.FindHeadPart(a_identifier);
            if (!entry) {
                return;
            }
            for (const auto& extra : entry->extraPartIds) {
                if (a_out.insert(extra).second) {
                    CollectExtras(a_catalog, extra, a_out);
                }
            }
        }

        // The character's extended sliders the description does not move,
        // appended after the described ones; a described slider wins (the
        // comparison ignores case, like the slider ini keys). Returns how
        // many were kept. Nothing is kept from an ActorFace whose sliders
        // were not read.
        std::size_t KeepExtendedSliders(Resolver::ResolvedFace& a_face, const ActorFace& a_actor)
        {
            if (!a_actor.customSliders) {
                return 0;
            }
            std::set<std::string> moved;
            for (const auto& morph : a_face.customMorphs) {
                moved.insert(Lower(morph.slider));
            }
            std::size_t kept = 0;
            for (const auto& slider : *a_actor.customSliders) {
                if (!moved.insert(Lower(slider.name)).second) {
                    continue;
                }
                Resolver::ResolvedCustomMorph morph;
                morph.slider = slider.name;
                morph.value  = slider.value;
                morph.origin = "character";
                a_face.customMorphs.push_back(std::move(morph));
                ++kept;
            }
            return kept;
        }

        constexpr auto kSlidersUnreadNote =
            "extended sliders: your character's were not read - only the described "
            "ones are in the preset";

        // The tint categories the spec describes. A makeup or mark entry
        // counts even at intensity 0: "no warpaint" is a description too, and
        // it clears the character's layers of that category.
        std::set<std::string> DescribedTintCategories(const AttrSpec::Spec& a_spec)
        {
            std::set<std::string> out;
            if (a_spec.skinColor) {
                out.insert("skin");
            }
            for (const auto& [category, request] : a_spec.makeup) {
                out.insert(category);
            }
            for (const auto& [category, request] : a_spec.marks) {
                out.insert(category);
            }
            return out;
        }
    }

    SliderRead ParseCustomSliders(const std::string& a_presetText)
    {
        SliderRead out;
        const auto root = nlohmann::json::parse(a_presetText, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            out.why = "the preset is not a JSON object";
            return out;
        }
        const auto morphs = root.find("morphs");
        if (morphs == root.end() || !morphs->is_object()) {
            out.why = "the preset has no morphs section";
            return out;
        }
        const auto custom = morphs->find("custom");
        if (custom == morphs->end()) {
            out.why = "the preset's morphs section has no custom key";
            return out;
        }
        if (custom->is_null()) {
            out.ok = true;
            return out;
        }
        if (!custom->is_array()) {
            out.why = "morphs.custom is neither null nor an array";
            return out;
        }
        for (const auto& entry : *custom) {
            if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() ||
                !entry.contains("value") || !entry["value"].is_number()) {
                out.sliders.clear();
                out.why = "a morphs.custom entry is not {name, value}";
                return out;
            }
            out.sliders.push_back({ entry["name"].get<std::string>(), entry["value"].get<double>() });
        }
        out.ok = true;
        return out;
    }

    std::string TintCategory(int a_type, const std::string& a_texture)
    {
        if (Lower(a_texture).find("freckle") != std::string::npos) {
            return "freckles";
        }
        // TintMask::Type, in header order (TintMask.h:11-30): 0 kFrekles,
        // 1 kLips, 2 kCheeks, 3 kEyeliner, 4 kUpperEyeSocket,
        // 5 kLowerEyeSocket, 6 kSkinTone, 7 kWarPaint ... 14 kDirt. The
        // resolver takes a warpaint from the race's Paint and None layers,
        // which are these 7 and 0.
        switch (a_type) {
        case 0: return "warpaint";
        case 1: return "lips";
        case 2: return "cheeks";
        case 3: return "eyeliner";
        case 4: return "eyesocket_upper";
        case 5: return "eyesocket_lower";
        case 6: return "skin";
        case 7: return "warpaint";
        case 14: return "dirt";
        default: return "";
        }
    }

    AttrSpec::Spec FillIdentity(const AttrSpec::Spec& a_spec, const ActorFace& a_actor,
        const CatalogModel::Catalog& a_catalog, std::vector<std::string>& a_notes)
    {
        AttrSpec::Spec out = a_spec;
        if (!out.sex) {
            out.sex = a_actor.female ? "female" : "male";
            a_notes.push_back(std::format("sex from your character: {}", *out.sex));
        }
        if (!out.race) {
            const auto it = std::find_if(a_catalog.races.begin(), a_catalog.races.end(),
                [&](const CatalogModel::RaceEntry& a_race) {
                    return a_race.playable && a_race.formIdentifier == a_actor.raceIdentifier;
                });
            if (it != a_catalog.races.end()) {
                out.race = it->editorID.empty() ? it->name : it->editorID;
                a_notes.push_back(std::format("race from your character: {}", *out.race));
            } else {
                a_notes.push_back(std::format(
                    "race: your character's race {} is not a playable race of the "
                    "catalog - the resolver picks one", a_actor.raceIdentifier));
            }
        }
        if (!out.weight) {
            out.weight = std::clamp(a_actor.weight, 0.0, 100.0);
            a_notes.push_back(std::format("weight from your character: {:.1f}", *out.weight));
        }
        return out;
    }

    Resolver::ResolvedFace Merge(const AttrSpec::Spec& a_spec,
        const Resolver::ResolvedFace& a_face, const ActorFace& a_actor,
        const CatalogModel::Catalog& a_catalog)
    {
        Resolver::ResolvedFace out = a_face;

        if (a_spec.newFace) {
            // A new face, but the character's extended sliders the spec does
            // not move stay (they belong to the character, not to a face), as
            // long as the race and sex are the character's.
            std::size_t keptSliders = 0;
            const bool  sameBody = a_face.raceIdentifier == a_actor.raceIdentifier &&
                                   a_face.female == a_actor.female;
            if (sameBody) {
                keptSliders = KeepExtendedSliders(out, a_actor);
            }
            out.notes.push_back("base new: what the description leaves out comes "
                                "from the race defaults, not from your character" +
                                std::string(keptSliders > 0 ? " (its extended sliders excepted)" : ""));
            if (keptSliders > 0) {
                out.notes.push_back(std::format(
                    "kept from your character: {} extended sliders", keptSliders));
            } else if (sameBody && !a_actor.customSliders) {
                out.notes.push_back(kSlidersUnreadNote);
            }
            return out;
        }
        if (a_face.raceIdentifier != a_actor.raceIdentifier || a_face.female != a_actor.female) {
            out.notes.push_back(std::format(
                "kept nothing of your character's face: the preset's {} is not your "
                "character's (head parts, tints and morphs belong to one race and sex)",
                a_face.raceIdentifier != a_actor.raceIdentifier ? "race" : "sex"));
            return out;
        }

        std::vector<std::string> kept;
        std::vector<std::string> generated;
        if (!a_spec.sex) {
            kept.push_back("sex");
        }
        if (!a_spec.race) {
            kept.push_back("race");
        }
        if (!a_spec.weight) {
            kept.push_back("weight");
        }

        // ------------------------------------------------------- head parts
        // A part the resolver matched by keyword wins its type; every other
        // type is the character's. A race default survives only for a type
        // the character has no part of.
        const auto typeOf = [&](const std::string& a_identifier) {
            const auto* entry = a_catalog.FindHeadPart(a_identifier);
            return entry ? static_cast<int>(entry->type) : -1;
        };
        // K10b E1: a "blank" part (the slot's "show nothing" option, put in by
        // a removal request) is the description's choice like a keyword
        // match: the character's own part of that type must not stay.
        // K10q (D133): "asked-to-show" (a plain "with a scar") is the
        // description's choice too - the slot counts in "from the description".
        const auto fromDescription = [](const Resolver::ResolvedPart& a_part) {
            return a_part.source == "keyword-match" || a_part.source == "blank" ||
                   a_part.source == "asked-to-show";
        };
        // K10q (D133): the character already has a part of the slot that
        // shows and serves the race and sex: the description is already
        // true, so that part stays. Only while Next was never pressed - a
        // pick walks the resolver's list.
        std::vector<Resolver::ResolvedPart> faceParts = a_face.headParts;
        for (auto& part : faceParts) {
            if (part.source != "asked-to-show") {
                continue;
            }
            const auto request = a_spec.parts.find(part.slot);
            if (request != a_spec.parts.end() && request->second.pick) {
                continue;
            }
            const int slotType = typeOf(part.formIdentifier);
            for (const auto& own : a_actor.headParts) {
                if (own.type < 0 || own.type != slotType) {
                    continue;
                }
                const auto* entry = a_catalog.FindHeadPart(own.formIdentifier);
                if (!entry || entry->extraPart || Resolver::IsBlankHeadPart(*entry) ||
                    (out.female ? !entry->female : !entry->male) ||
                    (!entry->validRaceIds.empty() &&
                        std::find(entry->validRaceIds.begin(), entry->validRaceIds.end(),
                            out.raceIdentifier) == entry->validRaceIds.end())) {
                    continue;
                }
                const auto listed = std::find_if(part.candidates.begin(), part.candidates.end(),
                    [&](const Resolver::PartCandidate& a_candidate) {
                        return a_candidate.formIdentifier == own.formIdentifier;
                    });
                part.formIdentifier = own.formIdentifier;
                part.editorID       = own.editorID;
                part.chosenIndex    = listed != part.candidates.end()
                                          ? static_cast<int>(listed - part.candidates.begin())
                                          : 0;
                out.notes.push_back(std::format(
                    "parts.{}: your character's {} already shows - it stays", part.slot,
                    own.editorID));
                break;
            }
        }
        std::set<int> generatedTypes;
        std::vector<Resolver::ResolvedPart> parts;
        for (const auto& part : faceParts) {
            if (fromDescription(part)) {
                generatedTypes.insert(typeOf(part.formIdentifier));
                parts.push_back(part);
                AddOnce(generated, part.slot);
            }
        }
        // A part the description replaces takes its extras with it (the old
        // hair's hairline would otherwise stay under the new one). An extra
        // that a part which stays also pulls in is not dropped. RaceMenu does
        // not write extras into a preset either - the engine adds a part's
        // extras when the part is applied - so the new part's are not listed.
        std::set<std::string> replacedExtras;
        std::set<std::string> keptExtras;
        for (const auto& part : a_actor.headParts) {
            if (part.type >= 0 && generatedTypes.contains(part.type)) {
                CollectExtras(a_catalog, part.formIdentifier, replacedExtras);
            }
        }
        // A part that is itself on its way out pulls nothing in.
        for (const auto& part : a_actor.headParts) {
            const bool replaced = part.type >= 0 && generatedTypes.contains(part.type);
            if (!replaced && !replacedExtras.contains(part.formIdentifier)) {
                CollectExtras(a_catalog, part.formIdentifier, keptExtras);
            }
        }
        std::set<int> actorTypes;
        std::size_t   droppedExtras = 0;
        for (const auto& part : a_actor.headParts) {
            if (part.type >= 0 && generatedTypes.contains(part.type)) {
                continue;
            }
            if (replacedExtras.contains(part.formIdentifier) &&
                !keptExtras.contains(part.formIdentifier)) {
                ++droppedExtras;
                continue;
            }
            actorTypes.insert(part.type);
            const auto* entry = a_catalog.FindHeadPart(part.formIdentifier);
            const bool  extra = entry && entry->extraPart;
            Resolver::ResolvedPart keptPart;
            keptPart.slot           = SlotName(part.type, extra);
            keptPart.formIdentifier = part.formIdentifier;
            keptPart.editorID       = part.editorID;
            keptPart.source         = "kept";
            parts.push_back(std::move(keptPart));
            AddOnce(kept, PartLabel(part.type, extra));
        }
        if (droppedExtras > 0) {
            out.notes.push_back(std::format(
                "{} extra part(s) of the part(s) the description replaces left with them",
                droppedExtras));
        }
        for (const auto& part : faceParts) {
            if (fromDescription(part)) {
                continue;
            }
            const int type = typeOf(part.formIdentifier);
            if (!actorTypes.contains(type) && !generatedTypes.contains(type)) {
                parts.push_back(part);
            }
        }
        for (const auto& [slot, request] : a_spec.parts) {
            if (request.keywords.empty() || request.remove) {
                continue;
            }
            const bool matched = std::any_of(faceParts.begin(), faceParts.end(),
                [&](const Resolver::ResolvedPart& a_part) {
                    return a_part.slot == slot && fromDescription(a_part);
                });
            if (!matched) {
                out.notes.push_back(std::format(
                    "parts.{}: no catalog match - your character's is kept", slot));
            }
        }
        out.headParts = std::move(parts);

        // K10c E2 (B13 item 2): "no beard" on a character with no beard asked
        // for something already true. The resolver cannot tell (it does not see
        // the character) and reports the missing blank variant; here the
        // character is known, so the warning goes when it has no part of that
        // slot. It stays when it has one: that part could not be removed.
        for (const auto& [slot, request] : a_spec.parts) {
            if (!request.remove) {
                continue;
            }
            const int slotType = slot == "scar"        ? static_cast<int>(PartType::kScar)
                               : slot == "facial_hair" ? static_cast<int>(PartType::kFacialHair)
                                                       : -1;
            if (slotType < 0) {
                continue;
            }
            const bool actorHasPart = std::any_of(a_actor.headParts.begin(), a_actor.headParts.end(),
                [&](const auto& a_part) { return a_part.type == slotType; });
            if (actorHasPart) {
                continue;
            }
            const auto attribute = "parts." + slot;
            if (std::erase_if(out.unresolved, [&](const Resolver::UnresolvedItem& a_item) {
                    return a_item.attribute == attribute;
                }) > 0) {
                out.notes.push_back(std::format(
                    "parts.{}: your character has none - nothing to remove", slot));
            }
        }

        // ------------------------------------------------------- hair color
        if (a_spec.hairColor && a_face.hairColorRGB) {
            generated.push_back("hair color");
        } else if (a_actor.hairColorRGB) {
            out.hairColorRGB        = a_actor.hairColorRGB;
            out.hairColorIdentifier = a_actor.hairColorIdentifier;
            out.hairColorName       = "your character's";
            kept.push_back("hair color");
        }

        // ----------------------------------------------------- head texture
        // K10h (D109): an age word or freckles chose one - it wins; otherwise
        // the character's stays.
        if (a_face.headTextureIdentifier) {
            generated.push_back("complexion");
        } else if (a_actor.headTextureIdentifier) {
            out.headTextureIdentifier = a_actor.headTextureIdentifier;
            kept.push_back("complexion");
        }

        // --------------------------------------------------- vanilla morphs
        if (a_actor.morphs.size() == out.morphs.size()) {
            std::size_t setCount  = 0;
            std::size_t keptCount = 0;
            for (std::size_t i = 0; i < out.morphs.size(); ++i) {
                if (a_face.morphSet[i]) {
                    ++setCount;
                } else {
                    out.morphs[i] = a_actor.morphs[i];
                    ++keptCount;
                }
            }
            if (keptCount > 0) {
                kept.push_back(std::format("{} face morphs", keptCount));
            }
            if (setCount > 0) {
                generated.push_back(std::format("{} face morphs", setCount));
            }
        }
        if (a_actor.presets.size() == out.presets.size()) {
            std::copy(a_actor.presets.begin(), a_actor.presets.end(), out.presets.begin());
            kept.push_back("face presets");
        }
        if (!a_face.customMorphs.empty()) {
            generated.push_back(std::format("{} extended sliders", a_face.customMorphs.size()));
        }
        // The character's own extended sliders the description does not move
        // (a described one wins). Read from a temporary RaceMenu preset.
        if (const auto keptSliders = KeepExtendedSliders(out, a_actor); keptSliders > 0) {
            kept.push_back(std::format("{} extended sliders", keptSliders));
        }

        // ------------------------------------------------------------ tints
        // The character's layers, by index. A layer of a described category
        // is cleared (alpha 0) unless the resolver wrote that index; the
        // resolver's layers of described categories go on top. A resolver
        // layer of a category the spec did not describe (the race-default
        // skin tone) only fills an index the character does not have.
        if (!a_actor.tints.empty()) {
            const auto described = DescribedTintCategories(a_spec);
            std::map<std::int64_t, Resolver::ResolvedTint> layers;
            std::size_t keptCount    = 0;
            std::size_t clearedCount = 0;
            for (const auto& tint : a_actor.tints) {
                const auto category = TintCategory(tint.type, tint.texture);
                Resolver::ResolvedTint layer{ tint.index, tint.texture, tint.colorARGB, "kept" };
                if (!category.empty() && described.contains(category)) {
                    layer.colorARGB &= 0x00FFFFFFu;
                    layer.category = category;
                    ++clearedCount;
                } else {
                    ++keptCount;
                }
                layers[tint.index] = std::move(layer);
            }
            for (const auto& tint : a_face.tints) {
                if (described.contains(tint.category)) {
                    if (layers.contains(tint.index) && layers[tint.index].category == "kept") {
                        --keptCount;
                    } else if (layers.contains(tint.index)) {
                        --clearedCount;
                    }
                    layers[tint.index] = tint;
                    AddOnce(generated, tint.category == "skin" ? "skin color" : tint.category);
                } else if (!layers.contains(tint.index)) {
                    layers[tint.index] = tint;
                }
            }
            out.tints.clear();
            for (auto& [index, layer] : layers) {
                out.tints.push_back(std::move(layer));
            }
            if (keptCount > 0) {
                kept.push_back(std::format("{} tint layers", keptCount));
            }
            if (clearedCount > 0) {
                out.notes.push_back(std::format(
                    "tints: {} layer(s) of your character cleared - the description "
                    "sets that category", clearedCount));
            }
        }

        out.notes.push_back("kept from your character: " +
                            (kept.empty() ? std::string("nothing") : Join(kept)));
        out.notes.push_back("from the description: " +
                            (generated.empty() ? std::string("nothing") : Join(generated)));
        if (!a_actor.customSliders) {
            out.notes.push_back(kSlidersUnreadNote);
        }
        return out;
    }
}
