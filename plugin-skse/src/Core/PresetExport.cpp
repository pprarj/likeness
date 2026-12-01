#include "PresetExport.h"

#include "Jslot.h"
#include "LiveCatalog.h"
#include "PlayerTints.h"

#include <filesystem>
#include <format>
#include <fstream>

namespace Likeness::Core::PresetExport
{
    namespace
    {
        // Shared with the live catalog builder since Fase 5 - same formatting
        // the skee64 source uses in GetFormIdentifier (FileUtils.cpp).
        using LiveCatalog::FormIdentifierOf;

        // ARGB packing confirmed in the skee64 source (PresetInterface.cpp):
        // (alpha*255)<<24 | red<<16 | green<<8 | blue.
        std::uint32_t PackTintColor(const RE::TintMask* a_tint)
        {
            const auto alpha = static_cast<std::uint32_t>(a_tint->alpha * 255.0f);
            return (alpha << 24) |
                   (static_cast<std::uint32_t>(a_tint->color.red) << 16) |
                   (static_cast<std::uint32_t>(a_tint->color.green) << 8) |
                   static_cast<std::uint32_t>(a_tint->color.blue);
        }
    }

    Jslot::CatalogIndex BuildInstalledIndex()
    {
        Jslot::CatalogIndex index;
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            spdlog::error("[jslot-export] TESDataHandler singleton is null");
            return index;
        }
        for (const auto* part : dataHandler->GetFormArray<RE::BGSHeadPart>()) {
            if (auto id = FormIdentifierOf(part); !id.empty()) {
                index.AddHeadPart(id);
            }
        }
        for (const auto* texture : dataHandler->GetFormArray<RE::BGSTextureSet>()) {
            if (auto id = FormIdentifierOf(texture); !id.empty()) {
                index.AddTextureSet(id);
            }
        }
        return index;
    }

    std::optional<KeepCurrent::ActorFace> ReadPlayerFace()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* npc    = player ? player->GetActorBase() : nullptr;
        if (!npc) {
            return std::nullopt;
        }

        KeepCurrent::ActorFace face;
        // Live race and the ACBS sex flag, as the Random identity lock reads
        // them (Actor.h:590, TESActorBaseData.h:103).
        if (auto* race = player->GetRace()) {
            face.raceIdentifier = FormIdentifierOf(race);
        }
        face.female = npc->IsFemale();
        face.weight = npc->weight;

        // TESNPC::headParts/numHeadParts (TESNPC.h:289-290); the part type is
        // BGSHeadPart::type (BGSHeadPart.h:85), the same read LiveCatalog uses.
        const auto numParts = static_cast<int>(npc->numHeadParts);
        for (int i = 0; i < numParts; ++i) {
            const auto* part = npc->headParts ? npc->headParts[i] : nullptr;
            if (!part) {
                continue;
            }
            auto identifier = FormIdentifierOf(part);
            if (identifier.empty()) {
                continue;
            }
            face.headParts.push_back({ std::move(identifier), part->GetFormEditorID(),
                static_cast<int>(part->type.get()) });
        }

        if (npc->headRelatedData && npc->headRelatedData->hairColor) {
            const auto& color = npc->headRelatedData->hairColor->color;
            face.hairColorRGB =
                (static_cast<std::uint32_t>(color.red) << 16) |
                (static_cast<std::uint32_t>(color.green) << 8) |
                static_cast<std::uint32_t>(color.blue);
            if (auto id = FormIdentifierOf(npc->headRelatedData->hairColor); !id.empty()) {
                face.hairColorIdentifier = std::move(id);
            }
        }
        if (npc->headRelatedData && npc->headRelatedData->faceDetails) {
            if (auto id = FormIdentifierOf(npc->headRelatedData->faceDetails); !id.empty()) {
                face.headTextureIdentifier = std::move(id);
            }
        }

        if (npc->faceData) {
            face.morphs.assign(
                std::begin(npc->faceData->morphs), std::end(npc->faceData->morphs));
            for (const auto part : npc->faceData->parts) {
                face.presets.push_back(static_cast<std::uint32_t>(part));
            }
        }

        // TintMask::texture/color/alpha/type (TintMask.h:33-36); index = the
        // position in the list, entries without a texture skipped - as
        // RunExport writes them.
        if (auto* tintList = PlayerTints::List(player)) {
            for (std::uint32_t i = 0; i < tintList->size(); ++i) {
                const auto* tint = (*tintList)[i];
                if (!tint || !tint->texture) {
                    continue;
                }
                face.tints.push_back({ static_cast<std::int64_t>(i),
                    tint->texture->textureName.c_str(), PackTintColor(tint),
                    static_cast<int>(tint->type.get()) });
            }
            spdlog::info("[tints] read {} tint layers with a texture from the player's list of {}",
                face.tints.size(), tintList->size());
        } else {
            spdlog::warn("[tints] no player tint list - the character's tints are not kept");
        }
        return face;
    }

    void RunExport()
    {
        spdlog::info("[jslot-export] hotkey pressed - exporting the player's current face");

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* npc    = player ? player->GetActorBase() : nullptr;
        if (!npc) {
            spdlog::error("[jslot-export] no player TESNPC (main menu?) - aborting");
            return;
        }

        Jslot::WriterChoices choices;
        choices.version = Jslot::ObservedVersionBlock();
        choices.weight  = npc->weight;
        spdlog::info("[jslot-export] weight = {}", npc->weight);

        // c1 - head parts from TESNPC::headParts/numHeadParts (TESNPC.h:289).
        const auto numParts = static_cast<int>(npc->numHeadParts);
        for (int i = 0; i < numParts; ++i) {
            const auto* part = npc->headParts ? npc->headParts[i] : nullptr;
            if (!part) {
                continue;
            }
            auto identifier = FormIdentifierOf(part);
            if (identifier.empty()) {
                spdlog::warn(
                    "[jslot-export] head part {:08X} has no source file "
                    "(dynamic form?) - skipped",
                    part->formID);
                continue;
            }
            spdlog::info("[jslot-export] headPart[{}] = {} ({})",
                i, identifier, part->GetFormEditorID());
            choices.headPartIdentifiers.push_back(std::move(identifier));
        }

        // Hair color: RGB packing confirmed in the skee64 source
        // (red<<16 | green<<8 | blue).
        if (npc->headRelatedData && npc->headRelatedData->hairColor) {
            const auto& color = npc->headRelatedData->hairColor->color;
            choices.hairColor =
                (static_cast<std::uint32_t>(color.red) << 16) |
                (static_cast<std::uint32_t>(color.green) << 8) |
                static_cast<std::uint32_t>(color.blue);
            spdlog::info("[jslot-export] hairColor = #{:06X}", *choices.hairColor);
        }

        // Head texture set (FTST).
        if (npc->headRelatedData && npc->headRelatedData->faceDetails) {
            auto identifier = FormIdentifierOf(npc->headRelatedData->faceDetails);
            if (!identifier.empty()) {
                spdlog::info("[jslot-export] headTexture = {}", identifier);
                choices.headTextureIdentifier = std::move(identifier);
            }
        }

        // c3 - the 19 vanilla morphs + 4 face presets, straight from
        // TESNPC::FaceData (morphs/parts, TESNPC.h:185-186). The skee64
        // source confirms the .jslot arrays use this exact array order.
        if (npc->faceData) {
            choices.vanillaMorphs.assign(
                std::begin(npc->faceData->morphs), std::end(npc->faceData->morphs));
            for (const auto part : npc->faceData->parts) {
                choices.facePresets.push_back(static_cast<std::uint32_t>(part));
            }
            std::string morphLine;
            for (const auto value : choices.vanillaMorphs) {
                morphLine += std::format("{:.3f} ", value);
            }
            spdlog::info("[jslot-export] vanilla morphs = [ {}]", morphLine);
            spdlog::info("[jslot-export] face presets = [ {} {} {} {} ]",
                choices.facePresets[0], choices.facePresets[1],
                choices.facePresets[2], choices.facePresets[3]);
        } else {
            spdlog::warn("[jslot-export] TESNPC::faceData is null - no vanilla morphs");
        }

        // c2 - tint layers from the player's live tint list. Index semantics
        // confirmed in the skee64 source: the array position is the index,
        // entries without a texture are skipped.
        if (auto* tintList = PlayerTints::List(player)) {
            for (std::uint32_t i = 0; i < tintList->size(); ++i) {
                const auto* tint = (*tintList)[i];
                if (!tint || !tint->texture) {
                    continue;
                }
                Jslot::TintLayer layer;
                layer.color   = PackTintColor(tint);
                layer.index   = i;
                layer.texture = tint->texture->textureName.c_str();
                spdlog::debug("[jslot-export] tint[{}] color={:08X} texture={}",
                    i, layer.color, layer.texture);
                choices.tints.push_back(std::move(layer));
            }
            spdlog::info("[jslot-export] {} tint layers collected", choices.tints.size());
        } else {
            spdlog::warn("[jslot-export] no player tint list - no tints exported");
        }

        // Resolvability gate (lesson L1): by construction everything above
        // came from live forms, but the gate stays real - nothing is written
        // if any reference fails to resolve against the installed catalog.
        const auto preset     = Jslot::BuildPreset(choices);
        const auto catalog    = BuildInstalledIndex();
        const auto unresolved = Jslot::FindUnresolvedReferences(preset, catalog);
        if (!unresolved.empty()) {
            for (const auto& reference : unresolved) {
                spdlog::error("[jslot-export] UNRESOLVED reference: {}", reference);
            }
            spdlog::error(
                "[jslot-export] {} unresolved reference(s) - preset NOT written "
                "(resolvability gate refused it)",
                unresolved.size());
            return;
        }
        spdlog::info("[jslot-export] resolvability gate passed - all references resolve");

        // Same folder RaceMenu reads its preset list from; relative to the
        // game root (the game's working directory), so MO2's VFS routes it
        // like any other runtime-written file.
        const std::filesystem::path target =
            "Data/SKSE/Plugins/CharGen/Presets/Likeness_Export.jslot";
        std::error_code errorCode;
        std::filesystem::create_directories(target.parent_path(), errorCode);
        if (errorCode) {
            spdlog::error("[jslot-export] create_directories failed: {}",
                errorCode.message());
            return;
        }

        const auto text = preset.ToText();
        std::ofstream stream(target, std::ios::binary | std::ios::trunc);
        if (!stream) {
            spdlog::error("[jslot-export] cannot open {} for writing", target.string());
            return;
        }
        stream << text;
        stream.close();

        spdlog::info(
            "[jslot-export] wrote {} bytes to {} (absolute: {}) - load it from "
            "RaceMenu's preset list to verify",
            text.size(), target.string(),
            std::filesystem::absolute(target, errorCode).string());
    }
}
