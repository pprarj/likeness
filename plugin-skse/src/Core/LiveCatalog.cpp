#include "LiveCatalog.h"

#include "MorphTargets.h"
#include "TriFile.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <iterator>
#include <optional>
#include <set>

namespace Likeness::Core::LiveCatalog
{
    using CatalogModel::Catalog;
    using CatalogModel::ColorEntry;
    using CatalogModel::HeadPartEntry;
    using CatalogModel::PartType;
    using CatalogModel::RaceEntry;
    using CatalogModel::RaceSexData;
    using CatalogModel::TintEntry;

    namespace
    {
        // Mirrors Catalog.cpp's SkinToneName - the resolver matches tint
        // categories against these exact strings (the attribute spec 2.7).
        using SkinTone = RE::TESRace::FaceRelatedData::TintAsset::TintLayer::SkinTone;

        const char* SkinToneName(SkinTone a_tone)
        {
            switch (a_tone) {
            case SkinTone::kNone: return "None";
            case SkinTone::kLipColor: return "LipColor";
            case SkinTone::kCheekColor: return "CheekColor";
            case SkinTone::kEyeliner: return "Eyeliner";
            case SkinTone::kEyeSocketUpper: return "EyeSocketUpper";
            case SkinTone::kEyeSocketLower: return "EyeSocketLower";
            case SkinTone::kSkinTone: return "SkinTone";
            case SkinTone::kPaint: return "Paint";
            case SkinTone::kLaughLines: return "LaughLines";
            case SkinTone::kCheekColorLower: return "CheekColorLower";
            case SkinTone::kNose: return "Nose";
            case SkinTone::kChin: return "Chin";
            case SkinTone::kNeck: return "Neck";
            case SkinTone::kForehead: return "Forehead";
            case SkinTone::kDirt: return "Dirt";
            default: return "Unknown";
            }
        }

        std::uint32_t PackRgb(const RE::Color& a_color)
        {
            return (static_cast<std::uint32_t>(a_color.red) << 16) |
                   (static_cast<std::uint32_t>(a_color.green) << 8) |
                   static_cast<std::uint32_t>(a_color.blue);
        }

        RaceSexData BuildRaceSex(const RE::TESRace::FaceRelatedData* a_faceData)
        {
            RaceSexData out;
            if (!a_faceData) {
                return out;
            }
            if (a_faceData->tintMasks) {
                for (const auto* asset : *a_faceData->tintMasks) {
                    if (!asset) {
                        continue;
                    }
                    TintEntry entry;
                    entry.tini     = asset->texture.index;
                    entry.typeName = SkinToneName(asset->texture.skinTone.get());
                    entry.texture  = asset->texture.file.textureName.c_str();
                    const auto* presetDefault = asset->texture.presetDefault;
                    entry.defaultRGB = presetDefault ? PackRgb(presetDefault->color) : 0;
                    out.tints.push_back(std::move(entry));
                }
            }
            if (a_faceData->availableHairColors) {
                for (const auto* color : *a_faceData->availableHairColors) {
                    if (auto id = FormIdentifierOf(color); !id.empty()) {
                        out.hairColorIds.push_back(std::move(id));
                    }
                }
            }
            if (a_faceData->headParts) {
                for (const auto* part : *a_faceData->headParts) {
                    if (auto id = FormIdentifierOf(part); !id.empty()) {
                        out.defaultHeadPartIds.push_back(std::move(id));
                    }
                }
            }
            // K10h (D109): the Complexion list. faceDetailsTextureSets is a
            // BSTArray<BGSTextureSet*>* (TESRace.h:279, may be null);
            // textures[] is TESTexture[kUsedTotal] (BGSTextureSet.h:49) with
            // textureName a BSFixedString (TESTexture.h:28); kHeight is TX04
            // (BSTextureSet.h:17-35) - the detail map that names the variant.
            if (a_faceData->faceDetailsTextureSets) {
                for (const auto* set : *a_faceData->faceDetailsTextureSets) {
                    if (!set) {
                        continue;
                    }
                    CatalogModel::FaceTextureEntry entry;
                    entry.formIdentifier = FormIdentifierOf(set);
                    const char* detail =
                        set->textures[RE::BSTextureSet::Textures::kHeight].textureName.c_str();
                    entry.detailMap = detail ? detail : "";
                    if (!entry.formIdentifier.empty()) {
                        out.faceTextures.push_back(std::move(entry));
                    }
                }
            }
            return out;
        }

        // Reads a Data-relative resource (loose file or inside a BSA) as
        // text. BSResourceNiBinaryStream(const char*) + good() confirmed in
        // BSResourceNiBinaryStream.h:26-32; the std::getline overload for
        // RE::NiBinaryStream in NiBinaryStream.h:94-128 (commonlib-scout,
        // this session). ASSUMPTION (V023): the path is resolved relative to
        // Data/ - the header does not state it, but the skee64 source passes
        // "Meshes\\..." paths to the same class for the same files.
        std::optional<std::string> ReadResourceText(const std::string& a_path)
        {
            RE::BSResourceNiBinaryStream stream(a_path.c_str());
            if (!stream.good()) {
                return std::nullopt;
            }
            std::string text;
            std::string line;
            while (std::getline(stream, line)) {
                text += line;
                text += '\n';
            }
            return text;
        }

        // Reads a whole Data-relative resource as bytes. ASSUMPTION (V025):
        // StreamBase::totalSize (StreamBase.h:77, found by commonlib-scout)
        // is the file size; the header only names it. read<> returns false on
        // a short read (NiBinaryStream.h:41-42, :69-76), so a wrong size
        // shows as nullopt, never as a silent truncation.
        std::optional<std::vector<std::uint8_t>> ReadResourceBytes(const std::string& a_path)
        {
            RE::BSResourceNiBinaryStream stream(a_path.c_str());
            if (!stream.good() || !stream.stream) {
                return std::nullopt;
            }
            const auto size = stream.stream->totalSize;
            constexpr std::uint32_t kMaxTriSize = 64u * 1024u * 1024u;
            if (size == 0 || size > kMaxTriSize) {
                return std::nullopt;
            }
            std::vector<std::uint8_t> bytes(size);
            if (!stream.read<std::uint8_t>(bytes.data(), size)) {
                return std::nullopt;
            }
            return bytes;
        }

        std::optional<MorphTargets::TriSummary> ReadTriSummary(const std::string& a_path)
        {
            const auto bytes = ReadResourceBytes(a_path);
            if (!bytes) {
                return std::nullopt;
            }
            const auto info = TriFile::Parse(bytes->data(), bytes->size());
            if (!info) {
                return std::nullopt;
            }
            MorphTargets::TriSummary out;
            out.vertexCount = info->header.vertexCount;
            for (auto name : info->morphNames) {
                std::transform(name.begin(), name.end(), name.begin(),
                    [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
                out.morphs.insert(std::move(name));
            }
            return out;
        }
    }

    std::map<std::string, Likeness::SliderCatalog::SliderSets> EnumerateExtendedSliders(
        TriSources* a_tri)
    {
        namespace Sliders = Likeness::SliderCatalog;

        std::map<std::string, Sliders::SliderSets> out;
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            return out;
        }

        // Same root the skee64 source uses (FaceMorphInterface.h:28 -
        // SLIDER_MOD_DIRECTORY, prefixed with "Meshes\\" in LoadMods:524).
        static constexpr const char* kRoot = "Meshes\\actors\\character\\FaceGenMorphs\\";

        std::vector<std::string> pluginNames;
        const auto*              fullMods = dataHandler->GetLoadedMods();
        for (std::uint8_t i = 0; i < dataHandler->GetLoadedModCount(); ++i) {
            if (fullMods[i]) {
                pluginNames.emplace_back(fullMods[i]->GetFilename());
            }
        }
        const auto* lightMods = dataHandler->GetLoadedLightMods();
        for (std::uint16_t i = 0; i < dataHandler->GetLoadedLightModCount(); ++i) {
            if (lightMods[i]) {
                pluginNames.emplace_back(lightMods[i]->GetFilename());
            }
        }

        std::map<std::string, Sliders::SliderSets> iniCache;
        std::size_t                                racesIniCount = 0;
        std::map<std::string, Likeness::SliderCatalog::SliderMorphSets> morphCache;
        for (const auto& plugin : pluginNames) {
            if (a_tri) {
                if (const auto morphsText = ReadResourceText(kRoot + plugin + "\\morphs.ini")) {
                    auto lines = MorphTargets::ParseMorphsIni(*morphsText);
                    a_tri->lines.insert(a_tri->lines.end(),
                        std::make_move_iterator(lines.begin()),
                        std::make_move_iterator(lines.end()));
                }
            }
            const auto racesText = ReadResourceText(kRoot + plugin + "\\races.ini");
            if (!racesText) {
                continue;  // plugin ships no slider data - the normal case
            }
            ++racesIniCount;
            for (const auto& [race, paths] : Sliders::ParseRacesIni(*racesText)) {
                for (auto token : paths) {
                    // ':' prefix = path relative to the facegenmorphs root
                    // instead of the plugin folder (skee64 ReadRaces:798-802)
                    std::string fullPath;
                    if (!token.empty() && token.front() == ':') {
                        fullPath = kRoot + token.substr(1);
                    } else {
                        fullPath = kRoot + plugin + "\\" + token;
                    }
                    auto cached = iniCache.find(fullPath);
                    if (cached == iniCache.end()) {
                        Sliders::SliderSets sets;
                        if (const auto text = ReadResourceText(fullPath)) {
                            sets = Sliders::ParseSlidersIni(*text);
                            if (a_tri) {
                                morphCache.emplace(fullPath, Sliders::ParseSliderMorphs(*text));
                            }
                        } else {
                            spdlog::warn(
                                "[live-catalog] slider ini {} referenced by "
                                "{}\\races.ini is unreadable", fullPath, plugin);
                        }
                        cached = iniCache.emplace(fullPath, std::move(sets)).first;
                    }
                    auto& target = out[race];
                    Sliders::MergeSliderNames(target.male, cached->second.male);
                    Sliders::MergeSliderNames(target.female, cached->second.female);
                    if (a_tri) {
                        if (const auto morphs = morphCache.find(fullPath);
                            morphs != morphCache.end()) {
                            auto& into = a_tri->sliderMorphs[race];
                            for (const auto& [slider, names] : morphs->second.male) {
                                into.male[slider] = names;
                            }
                            for (const auto& [slider, names] : morphs->second.female) {
                                into.female[slider] = names;
                            }
                        }
                    }
                }
            }
        }
        spdlog::info(
            "[live-catalog] extended sliders: {} plugin races.ini read, "
            "{} race entries", racesIniCount, out.size());
        return out;
    }

    std::string FormIdentifierOf(const RE::TESForm* a_form)
    {
        if (!a_form) {
            return {};
        }
        const auto* file = a_form->GetFile(0);
        if (!file) {
            return {};
        }
        return std::format("{}|{:06X}", file->GetFilename(), a_form->formID & 0xFFFFFF);
    }

    Catalog Build()
    {
        Catalog out;
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            spdlog::error("[live-catalog] TESDataHandler singleton is null");
            return out;
        }

        for (const auto* part : dataHandler->GetFormArray<RE::BGSHeadPart>()) {
            if (!part) {
                continue;
            }
            HeadPartEntry entry;
            entry.formIdentifier = FormIdentifierOf(part);
            if (entry.formIdentifier.empty()) {
                continue;
            }
            entry.editorID  = part->GetFormEditorID();
            entry.name      = part->fullName.c_str();
            entry.type      = static_cast<PartType>(part->type.get());
            entry.playable  = part->flags.all(RE::BGSHeadPart::Flag::kPlayable);
            entry.extraPart = part->flags.all(RE::BGSHeadPart::Flag::kIsExtraPart);
            entry.male      = part->flags.all(RE::BGSHeadPart::Flag::kMale);
            entry.female    = part->flags.all(RE::BGSHeadPart::Flag::kFemale);
            // BGSHeadPart.h:86 BSTArray<BGSHeadPart*> extraParts.
            for (const auto* extra : part->extraParts) {
                if (auto id = FormIdentifierOf(extra); !id.empty()) {
                    entry.extraPartIds.push_back(std::move(id));
                }
            }
            // RNAM (BGSHeadPart.h:90). ASSUMPTION (V016): an absent list is
            // treated as unrestricted; the warning pass only fires when the
            // list exists and the race is not in it.
            if (part->validRaces) {
                for (const auto* form : part->validRaces->forms) {
                    if (auto id = FormIdentifierOf(form); !id.empty()) {
                        entry.validRaceIds.push_back(std::move(id));
                    }
                }
            }
            // chargen .tri path: BGSHeadPart.h:88 morphs[kChargenMorph],
            // string via TESModel::GetModel (TESModel.h:29). Relative to
            // Meshes\ is an ASSUMPTION (V025); NormalizePath tolerates both.
            if (const char* tri = part->morphs[RE::BGSHeadPart::MorphIndices::kChargenMorph].GetModel();
                tri && tri[0] != '\0') {
                entry.chargenTri = MorphTargets::NormalizePath(tri);
            }
            // K10n (D126): the part's own mesh. BGSHeadPart derives from
            // TESModelTextureSwap : TESModel (BGSHeadPart.h:13-17,
            // TESModelTextureSwap.h:9); TESModel::GetModel returns the MODL
            // string (TESModel.h:29). Empty = the part shows nothing.
            const char* mesh = part->GetModel();
            entry.meshless   = !mesh || mesh[0] == '\0';
            out.headParts.push_back(std::move(entry));
        }

        for (const auto* color : dataHandler->GetFormArray<RE::BGSColorForm>()) {
            if (!color) {
                continue;
            }
            ColorEntry entry;
            entry.formIdentifier = FormIdentifierOf(color);
            if (entry.formIdentifier.empty()) {
                continue;
            }
            entry.name     = color->fullName.c_str();
            entry.rgb      = PackRgb(color->color);
            entry.playable = color->IsPlayable();
            out.colors.push_back(std::move(entry));
        }

        TriSources triSources;
        const auto extendedSliders = EnumerateExtendedSliders(&triSources);

        // .tri index for the extended-slider filter (MorphTargets.h): every
        // distinct chargen tri of an installed head part, plus the extension
        // tris morphs.ini attaches to them.
        {
            std::set<std::string> hosts;
            for (const auto& part : out.headParts) {
                if (!part.chargenTri.empty()) {
                    hosts.insert(part.chargenTri);
                }
            }
            static constexpr const char* kMeshes  = "Meshes\\";
            static constexpr const char* kMorphs  = "Meshes\\actors\\character\\facegenmorphs\\morphs\\";
            out.morphIndex = MorphTargets::BuildIndex(triSources.lines, hosts,
                [](const std::string& a_path) { return ReadTriSummary(kMeshes + a_path); },
                [](const std::string& a_path) { return ReadTriSummary(kMorphs + a_path); });
            std::size_t readable = 0;
            std::size_t extensions = 0;
            for (const auto& [path, host] : out.morphIndex.hosts) {
                readable += host.self ? 1 : 0;
                extensions += host.extensions.size();
            }
            spdlog::info("[live-catalog] tri filter: {} chargen tri hosts ({} readable), "
                "{} extension tri attached, {} morphs.ini extension lines",
                out.morphIndex.hosts.size(), readable, extensions, triSources.lines.size());
        }
        for (const auto* race : dataHandler->GetFormArray<RE::TESRace>()) {
            if (!race || !race->data.flags.all(RE::RACE_DATA::Flag::kPlayable)) {
                continue;
            }
            RaceEntry entry;
            entry.formIdentifier = FormIdentifierOf(race);
            if (entry.formIdentifier.empty()) {
                continue;
            }
            entry.editorID = race->GetFormEditorID();
            entry.name     = race->fullName.c_str();
            entry.playable = true;
            entry.male     = BuildRaceSex(race->faceRelatedData[RE::SEXES::kMale]);
            entry.female   = BuildRaceSex(race->faceRelatedData[RE::SEXES::kFemale]);
            if (const auto sliders = extendedSliders.find(entry.editorID);
                sliders != extendedSliders.end()) {
                entry.male.extendedSliders   = sliders->second.male;
                entry.female.extendedSliders = sliders->second.female;
            }
            if (const auto morphs = triSources.sliderMorphs.find(entry.editorID);
                morphs != triSources.sliderMorphs.end()) {
                entry.male.sliderMorphs   = morphs->second.male;
                entry.female.sliderMorphs = morphs->second.female;
            }
            out.races.push_back(std::move(entry));
        }

        spdlog::info("[live-catalog] built: {} head parts, {} colors, {} playable races",
            out.headParts.size(), out.colors.size(), out.races.size());
        return out;
    }
}
