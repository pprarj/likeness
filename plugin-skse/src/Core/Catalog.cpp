// Catalog.cpp
// Likeness - Fase 1 (the design spec): catalogo de leitura.
//
// Every API call in this file was confirmed against the vendored headers by
// commonlib-scout before being written (the project rules) - see the Fase 1
// session notes in the decision log for the confirmation record. Highlights
// that shaped the design:
//
// - GetFormArray<T>() resolves via T::FORMTYPE (compile-time), confirmed
//   present on BGSHeadPart/BGSTextureSet/BGSColorForm/TESRace - closes V010.
// - BGSTextureSet and BGSColorForm do NOT override GetFormEditorID(); the
//   TESForm default returns "". They are identified here by diffuse texture
//   path and full name respectively.
// - FaceRelatedData's tintMasks/availableHairColors/headParts are pointers
//   to arrays (BSTArray<T*>*) - null-checked before every iteration.
// - Full per-sex face data is dumped only for playable races; non-playable
//   races get a single summary line each, or the dump would balloon with
//   hundreds of creature races nobody can select at chargen.

#include "Catalog.h"

#include "LiveCatalog.h"
#include "Version.h"

#include "../../extern/skee-modderresource/IPluginInterface.h"

#include <format>
#include <fstream>
#include <string>
#include <vector>

namespace
{
	// JSON string escaping. The engine hands out strings in the game's local
	// codepage (typically Windows-1252), NOT UTF-8. Any byte >= 0x80 is
	// escaped as \u00XX under a Latin-1 reading - close enough for an
	// inspection dump, and it keeps the emitted file pure ASCII.
	std::string EscapeJson(const char* a_text)
	{
		std::string out;
		if (!a_text) {
			return out;
		}
		for (const unsigned char* p = reinterpret_cast<const unsigned char*>(a_text); *p; ++p) {
			const unsigned char c = *p;
			if (c == '"') {
				out += "\\\"";
			} else if (c == '\\') {
				out += "\\\\";
			} else if (c < 0x20 || c >= 0x7F) {
				out += std::format("\\u{:04X}", static_cast<unsigned>(c));
			} else {
				out += static_cast<char>(c);
			}
		}
		return out;
	}

	const char* HeadPartTypeName(RE::BGSHeadPart::HeadPartType a_type)
	{
		switch (a_type) {
		case RE::BGSHeadPart::HeadPartType::kMisc:
			return "Misc";
		case RE::BGSHeadPart::HeadPartType::kFace:
			return "Face";
		case RE::BGSHeadPart::HeadPartType::kEyes:
			return "Eyes";
		case RE::BGSHeadPart::HeadPartType::kHair:
			return "Hair";
		case RE::BGSHeadPart::HeadPartType::kFacialHair:
			return "FacialHair";
		case RE::BGSHeadPart::HeadPartType::kScar:
			return "Scar";
		case RE::BGSHeadPart::HeadPartType::kEyebrows:
			return "Eyebrows";
		default:
			return "Unknown";
		}
	}

	using SkinTone = RE::TESRace::FaceRelatedData::TintAsset::TintLayer::SkinTone;

	const char* SkinToneName(SkinTone a_tone)
	{
		switch (a_tone) {
		case SkinTone::kNone:
			return "None";
		case SkinTone::kLipColor:
			return "LipColor";
		case SkinTone::kCheekColor:
			return "CheekColor";
		case SkinTone::kEyeliner:
			return "Eyeliner";
		case SkinTone::kEyeSocketUpper:
			return "EyeSocketUpper";
		case SkinTone::kEyeSocketLower:
			return "EyeSocketLower";
		case SkinTone::kSkinTone:
			return "SkinTone";
		case SkinTone::kPaint:
			return "Paint";
		case SkinTone::kLaughLines:
			return "LaughLines";
		case SkinTone::kCheekColorLower:
			return "CheekColorLower";
		case SkinTone::kNose:
			return "Nose";
		case SkinTone::kChin:
			return "Chin";
		case SkinTone::kNeck:
			return "Neck";
		case SkinTone::kForehead:
			return "Forehead";
		case SkinTone::kDirt:
			return "Dirt";
		default:
			return "Unknown";
		}
	}

	std::string FileNameOf(const RE::TESForm* a_form)
	{
		// GetFile(0) = the file that originally defined the form (index 0 of
		// sourceFiles), as opposed to the default -1 = last/winning override.
		const auto* file = a_form ? a_form->GetFile(0) : nullptr;
		return file ? std::string(file->GetFilename()) : std::string("unknown");
	}

	std::string ColorHex(const RE::Color& a_color)
	{
		return std::format("#{:02X}{:02X}{:02X}",
			a_color.red, a_color.green, a_color.blue);
	}

	// Collects the morph names the SKEE BodyMorph interface currently knows.
	// NOTE (goes for the dump reader too): this is the string table of morphs
	// IN USE, populated as saves/actors bring morphs in - at the main menu it
	// may legitimately be empty. The re-dump hotkey exists for exactly that:
	// dump again after loading a save.
	class MorphNameCollector : public SKEE::IBodyMorphInterface::StringVisitor
	{
	public:
		void Visit(const char* a_name) override
		{
			if (a_name) {
				names.emplace_back(a_name);
			}
		}

		std::vector<std::string> names;
	};
}

namespace Likeness::Core::Catalog
{
	bool Dump(SKEE::IInterfaceMap* a_interfaceMap)
	{
		auto* dataHandler = RE::TESDataHandler::GetSingleton();
		if (!dataHandler) {
			spdlog::error("[catalog] TESDataHandler singleton is null - dump aborted");
			return false;
		}

		auto path = SKSE::log::log_directory();
		if (!path) {
			spdlog::error("[catalog] SKSE log directory unavailable - dump aborted");
			return false;
		}
		*path /= "Likeness_Catalog.json";

		std::ofstream out(path->string(), std::ios::trunc);
		if (!out) {
			spdlog::error("[catalog] could not open {} for writing", path->string());
			return false;
		}

		const auto& headParts = dataHandler->GetFormArray<RE::BGSHeadPart>();
		const auto& textureSets = dataHandler->GetFormArray<RE::BGSTextureSet>();
		const auto& colorForms = dataHandler->GetFormArray<RE::BGSColorForm>();
		const auto& races = dataHandler->GetFormArray<RE::TESRace>();

		SKEE::IBodyMorphInterface* bodyMorph = nullptr;
		if (a_interfaceMap) {
			bodyMorph = static_cast<SKEE::IBodyMorphInterface*>(
				a_interfaceMap->QueryInterface("BodyMorph"));
		}

		MorphNameCollector morphNames;
		if (bodyMorph) {
			bodyMorph->VisitStrings(morphNames);
		}

		out << "{\n";
		out << std::format(
			"  \"meta\": {{ \"plugin\": \"Likeness\", \"version\": \"{}\", "
			"\"runtime\": \"{}\" }},\n",
			Likeness::Version::kString,
			REL::Module::IsAE() ? "AE" : (REL::Module::IsSE() ? "SE" : "other"));

		out << std::format(
			"  \"counts\": {{ \"headParts\": {}, \"textureSets\": {}, "
			"\"colorForms\": {}, \"races\": {}, \"bodyMorphNames\": {} }},\n",
			headParts.size(), textureSets.size(), colorForms.size(),
			races.size(), morphNames.names.size());

		// -------------------------------------------------------------- HDPT
		out << "  \"headParts\": [\n";
		bool first = true;
		for (const auto* part : headParts) {
			if (!part) {
				continue;
			}
			if (!first) {
				out << ",\n";
			}
			first = false;
			out << std::format(
				"    {{ \"formID\": \"{:08X}\", \"editorID\": \"{}\", "
				"\"name\": \"{}\", \"type\": \"{}\", \"playable\": {}, "
				"\"extraPart\": {}, \"male\": {}, \"female\": {}, "
				"\"model\": \"{}\", \"file\": \"{}\" }}",
				part->GetFormID(),
				EscapeJson(part->GetFormEditorID()),
				EscapeJson(part->fullName.c_str()),
				HeadPartTypeName(part->type.get()),
				part->flags.all(RE::BGSHeadPart::Flag::kPlayable),
				part->flags.all(RE::BGSHeadPart::Flag::kIsExtraPart),
				part->flags.all(RE::BGSHeadPart::Flag::kMale),
				part->flags.all(RE::BGSHeadPart::Flag::kFemale),
				EscapeJson(part->model.c_str()),
				EscapeJson(FileNameOf(part).c_str()));
		}
		out << "\n  ],\n";

		// -------------------------------------------------------------- TXST
		// No usable editorID on this type (TESForm default returns "") -
		// identified by diffuse texture path instead.
		out << "  \"textureSets\": [\n";
		first = true;
		for (const auto* set : textureSets) {
			if (!set) {
				continue;
			}
			if (!first) {
				out << ",\n";
			}
			first = false;
			out << std::format(
				"    {{ \"formID\": \"{:08X}\", \"diffuse\": \"{}\", \"file\": \"{}\" }}",
				set->GetFormID(),
				EscapeJson(set->textures[RE::BSTextureSet::Textures::kDiffuse].textureName.c_str()),
				EscapeJson(FileNameOf(set).c_str()));
		}
		out << "\n  ],\n";

		// -------------------------------------------------------------- CLFM
		// Same editorID limitation as TXST - identified by full name.
		out << "  \"colorForms\": [\n";
		first = true;
		for (const auto* color : colorForms) {
			if (!color) {
				continue;
			}
			if (!first) {
				out << ",\n";
			}
			first = false;
			out << std::format(
				"    {{ \"formID\": \"{:08X}\", \"name\": \"{}\", "
				"\"color\": \"{}\", \"playable\": {}, \"file\": \"{}\" }}",
				color->GetFormID(),
				EscapeJson(color->fullName.c_str()),
				ColorHex(color->color),
				color->IsPlayable(),
				EscapeJson(FileNameOf(color).c_str()));
		}
		out << "\n  ],\n";

		// -------------------------------------------------------------- RACE
		// Extended face slider names per race (D022) - same enumeration the
		// resolver's live catalog uses, so the dump-driven offline tests see
		// exactly what the runtime sees.
		const auto extendedSliders = Likeness::Core::LiveCatalog::EnumerateExtendedSliders();
		out << "  \"races\": [\n";
		first = true;
		for (const auto* race : races) {
			if (!race) {
				continue;
			}
			if (!first) {
				out << ",\n";
			}
			first = false;

			const bool playable = race->data.flags.all(RE::RACE_DATA::Flag::kPlayable);
			out << std::format(
				"    {{ \"formID\": \"{:08X}\", \"editorID\": \"{}\", "
				"\"name\": \"{}\", \"playable\": {}, \"file\": \"{}\"",
				race->GetFormID(),
				EscapeJson(race->GetFormEditorID()),
				EscapeJson(race->fullName.c_str()),
				playable,
				EscapeJson(FileNameOf(race).c_str()));

			// Full face data only for playable races (see file header note).
			if (playable) {
				for (auto sex : { RE::SEXES::kMale, RE::SEXES::kFemale }) {
					const auto* faceData = race->faceRelatedData[sex];
					const char* sexName = (sex == RE::SEXES::kMale) ? "male" : "female";
					if (!faceData) {
						out << std::format(", \"{}\": null", sexName);
						continue;
					}

					out << std::format(", \"{}\": {{ ", sexName);

					out << "\"tintMasks\": [";
					bool firstTint = true;
					if (faceData->tintMasks) {
						for (const auto* asset : *faceData->tintMasks) {
							if (!asset) {
								continue;
							}
							if (!firstTint) {
								out << ", ";
							}
							firstTint = false;
							const auto* presetDefault = asset->texture.presetDefault;
							out << std::format(
								"{{ \"index\": {}, \"skinTone\": \"{}\", "
								"\"texture\": \"{}\", \"defaultColor\": \"{}\", "
								"\"presetColors\": {} }}",
								asset->texture.index,
								SkinToneName(asset->texture.skinTone.get()),
								EscapeJson(asset->texture.file.textureName.c_str()),
								presetDefault ? ColorHex(presetDefault->color) : "none",
								asset->presets.colors.size());
						}
					}
					out << "], ";

					out << "\"hairColors\": [";
					bool firstColor = true;
					if (faceData->availableHairColors) {
						for (const auto* hairColor : *faceData->availableHairColors) {
							if (!hairColor) {
								continue;
							}
							if (!firstColor) {
								out << ", ";
							}
							firstColor = false;
							out << std::format("\"{:08X}\"", hairColor->GetFormID());
						}
					}
					out << "], ";

					out << "\"headParts\": [";
					bool firstPart = true;
					if (faceData->headParts) {
						for (const auto* racePart : *faceData->headParts) {
							if (!racePart) {
								continue;
							}
							if (!firstPart) {
								out << ", ";
							}
							firstPart = false;
							out << std::format("\"{:08X}\"", racePart->GetFormID());
						}
					}
					out << "], ";

					out << "\"extendedSliders\": [";
					bool firstSlider = true;
					if (const auto sliders =
							extendedSliders.find(race->GetFormEditorID());
						sliders != extendedSliders.end()) {
						const auto& names = (sex == RE::SEXES::kMale)
						                        ? sliders->second.male
						                        : sliders->second.female;
						for (const auto& name : names) {
							if (!firstSlider) {
								out << ", ";
							}
							firstSlider = false;
							out << std::format("\"{}\"", EscapeJson(name.c_str()));
						}
					}
					out << "], ";

					// K10h (D109): the Complexion list with each set's detail
					// map (TX04, kHeight), read back by CatalogModel.
					out << "\"faceTextures\": [";
					bool firstFace = true;
					if (faceData->faceDetailsTextureSets) {
						for (const auto* set : *faceData->faceDetailsTextureSets) {
							if (!set) {
								continue;
							}
							if (!firstFace) {
								out << ", ";
							}
							firstFace = false;
							out << std::format("{{ \"id\": \"{}\", \"detailMap\": \"{}\" }}",
								EscapeJson(LiveCatalog::FormIdentifierOf(set).c_str()),
								EscapeJson(set->textures[RE::BSTextureSet::Textures::kHeight]
										.textureName.c_str()));
						}
					}
					out << "], ";

					out << std::format(
						"\"faceDetailsTextureSets\": {} }}",
						faceData->faceDetailsTextureSets
							? faceData->faceDetailsTextureSets->size()
							: 0);
				}
			}
			out << " }";
		}
		out << "\n  ],\n";

		// --------------------------------------------------- BodyMorph names
		out << std::format(
			"  \"bodyMorphAvailable\": {},\n", bodyMorph != nullptr);
		out << "  \"bodyMorphNames\": [\n";
		first = true;
		for (const auto& name : morphNames.names) {
			if (!first) {
				out << ",\n";
			}
			first = false;
			out << std::format("    \"{}\"", EscapeJson(name.c_str()));
		}
		out << "\n  ]\n";
		out << "}\n";

		out.close();

		spdlog::info(
			"[catalog] dump written to {} - headParts={}, textureSets={}, "
			"colorForms={}, races={}, bodyMorphNames={} (bodyMorph interface {})",
			path->string(), headParts.size(), textureSets.size(),
			colorForms.size(), races.size(), morphNames.names.size(),
			bodyMorph ? "available" : "UNAVAILABLE");

		return true;
	}
}
