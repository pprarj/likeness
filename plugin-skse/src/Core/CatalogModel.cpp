#include "CatalogModel.h"

#include <algorithm>
#include <format>

namespace Likeness::CatalogModel
{
    namespace
    {
        // Same identifier format the writer and the skee64 source use:
        // defining file + FormID & 0xFFFFFF, %06X.
        std::string IdentifierFromDump(const Json& a_entry)
        {
            const auto file = a_entry.value("file", std::string{});
            const auto id   = a_entry.value("formID", std::string{});
            if (file.empty() || file == "unknown" || id.empty()) {
                return {};
            }
            const auto raw = std::stoull(id, nullptr, 16);
            return std::format("{}|{:06X}", file, raw & 0xFFFFFF);
        }

        std::uint32_t RgbFromHex(const std::string& a_hex)
        {
            if (a_hex.size() != 7 || a_hex.front() != '#') {
                return 0;
            }
            return static_cast<std::uint32_t>(std::stoul(a_hex.substr(1), nullptr, 16));
        }

        RaceSexData ParseRaceSex(const Json& a_sex, const Json& a_dump)
        {
            RaceSexData out;
            for (const auto& tint : a_sex.value("tintMasks", Json::array())) {
                TintEntry entry;
                entry.tini       = tint.value("index", 0);
                entry.typeName   = tint.value("skinTone", std::string{});
                entry.texture    = tint.value("texture", std::string{});
                entry.defaultRGB = RgbFromHex(tint.value("defaultColor", std::string{}));
                out.tints.push_back(std::move(entry));
            }

            // hairColors / headParts are raw runtime FormIDs in the dump;
            // resolve them to identifiers through the global lists.
            const auto resolve = [&](const std::string& a_rawId,
                                      const char*        a_listKey) -> std::string {
                for (const auto& item : a_dump.value(a_listKey, Json::array())) {
                    if (item.value("formID", std::string{}) == a_rawId) {
                        return IdentifierFromDump(item);
                    }
                }
                return {};
            };
            for (const auto& raw : a_sex.value("hairColors", Json::array())) {
                if (auto id = resolve(raw.get<std::string>(), "colorForms"); !id.empty()) {
                    out.hairColorIds.push_back(std::move(id));
                }
            }
            for (const auto& raw : a_sex.value("headParts", Json::array())) {
                if (auto id = resolve(raw.get<std::string>(), "headParts"); !id.empty()) {
                    out.defaultHeadPartIds.push_back(std::move(id));
                }
            }
            // K10h: { "id": "Plugin.esm|XXXXXX", "detailMap": "..." } entries.
            for (const auto& face : a_sex.value("faceTextures", Json::array())) {
                if (!face.is_object()) {
                    continue;
                }
                FaceTextureEntry entry;
                entry.formIdentifier = face.value("id", std::string{});
                entry.detailMap      = face.value("detailMap", std::string{});
                if (!entry.formIdentifier.empty()) {
                    out.faceTextures.push_back(std::move(entry));
                }
            }
            for (const auto& name : a_sex.value("extendedSliders", Json::array())) {
                if (name.is_string()) {
                    out.extendedSliders.push_back(name.get<std::string>());
                }
            }
            std::sort(out.extendedSliders.begin(), out.extendedSliders.end());
            out.extendedSliders.erase(
                std::unique(out.extendedSliders.begin(), out.extendedSliders.end()),
                out.extendedSliders.end());
            return out;
        }
    }

    bool RaceSexData::HasExtendedSlider(const std::string& a_name) const
    {
        return std::binary_search(extendedSliders.begin(), extendedSliders.end(),
            a_name);
    }

    PartType PartTypeFromName(const std::string& a_name)
    {
        if (a_name == "Misc") return PartType::kMisc;
        if (a_name == "Face") return PartType::kFace;
        if (a_name == "Eyes") return PartType::kEyes;
        if (a_name == "Hair") return PartType::kHair;
        if (a_name == "FacialHair") return PartType::kFacialHair;
        if (a_name == "Scar") return PartType::kScar;
        if (a_name == "Eyebrows") return PartType::kEyebrows;
        return PartType::kUnknown;
    }

    const char* PartTypeName(PartType a_type)
    {
        switch (a_type) {
        case PartType::kMisc: return "Misc";
        case PartType::kFace: return "Face";
        case PartType::kEyes: return "Eyes";
        case PartType::kHair: return "Hair";
        case PartType::kFacialHair: return "FacialHair";
        case PartType::kScar: return "Scar";
        case PartType::kEyebrows: return "Eyebrows";
        default: return "Unknown";
        }
    }

    const HeadPartEntry* Catalog::FindHeadPart(const std::string& a_formIdentifier) const
    {
        const auto it = std::find_if(headParts.begin(), headParts.end(),
            [&](const HeadPartEntry& a_entry) {
                return a_entry.formIdentifier == a_formIdentifier;
            });
        return it != headParts.end() ? &*it : nullptr;
    }

    const ColorEntry* Catalog::FindColor(const std::string& a_formIdentifier) const
    {
        const auto it = std::find_if(colors.begin(), colors.end(),
            [&](const ColorEntry& a_entry) {
                return a_entry.formIdentifier == a_formIdentifier;
            });
        return it != colors.end() ? &*it : nullptr;
    }

    Catalog LoadFromDumpJson(const Json& a_dump)
    {
        Catalog out;

        for (const auto& part : a_dump.value("headParts", Json::array())) {
            HeadPartEntry entry;
            entry.formIdentifier = IdentifierFromDump(part);
            if (entry.formIdentifier.empty()) {
                continue;
            }
            entry.editorID  = part.value("editorID", std::string{});
            entry.name      = part.value("name", std::string{});
            entry.type      = PartTypeFromName(part.value("type", std::string{}));
            entry.playable  = part.value("playable", false);
            entry.extraPart = part.value("extraPart", false);
            entry.male      = part.value("male", false);
            entry.female    = part.value("female", false);
            // K10n (D126): the dump writes "model" for every part; a dump
            // without the key says nothing, so the part is not meshless.
            if (const auto model = part.find("model");
                model != part.end() && model->is_string()) {
                entry.meshless = model->get<std::string>().empty();
            }
            out.headParts.push_back(std::move(entry));
        }

        for (const auto& color : a_dump.value("colorForms", Json::array())) {
            ColorEntry entry;
            entry.formIdentifier = IdentifierFromDump(color);
            if (entry.formIdentifier.empty()) {
                continue;
            }
            entry.name     = color.value("name", std::string{});
            entry.rgb      = RgbFromHex(color.value("color", std::string{}));
            entry.playable = color.value("playable", false);
            out.colors.push_back(std::move(entry));
        }

        for (const auto& race : a_dump.value("races", Json::array())) {
            if (!race.value("playable", false)) {
                continue;
            }
            RaceEntry entry;
            entry.formIdentifier = IdentifierFromDump(race);
            if (entry.formIdentifier.empty()) {
                continue;
            }
            entry.editorID = race.value("editorID", std::string{});
            entry.name     = race.value("name", std::string{});
            entry.playable = true;
            if (race.contains("male")) {
                entry.male = ParseRaceSex(race["male"], a_dump);
            }
            if (race.contains("female")) {
                entry.female = ParseRaceSex(race["female"], a_dump);
            }
            out.races.push_back(std::move(entry));
        }

        return out;
    }
}
