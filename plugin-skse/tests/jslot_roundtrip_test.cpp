// Offline test harness for the .jslot model (src/Core/Jslot.*).
//
// Test 1 is the mandatory round-trip self-test (the project rules):
// every real RaceMenu-produced fixture in tests/fixtures/ is parsed into the
// typed model, re-serialized, and compared semantically field by field
// against the original tree. The writer is not allowed to produce anything
// until this passes against at least two distinct real files.
//
// Usage: jslot_tests [fixtures-dir]   (default: tests/fixtures)

#include "Core/Jslot.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Likeness::Jslot::BuildPreset;
using Likeness::Jslot::CatalogIndex;
using Likeness::Jslot::FindUnresolvedReferences;
using Likeness::Jslot::Json;
using Likeness::Jslot::ObservedVersionBlock;
using Likeness::Jslot::ParseError;
using Likeness::Jslot::Preset;
using Likeness::Jslot::TintLayer;
using Likeness::Jslot::WriterChoices;

namespace
{
    int g_failures = 0;
    int g_checks   = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        ++g_checks;
        if (a_ok) {
            std::cout << "  PASS  " << a_label << "\n";
        } else {
            ++g_failures;
            std::cout << "  FAIL  " << a_label << "\n";
        }
    }

    // Prints every path where two JSON trees differ (bounded output).
    void PrintDiff(const Json& a_lhs, const Json& a_rhs, const std::string& a_path, int& a_budget)
    {
        if (a_budget <= 0) {
            return;
        }
        if (a_lhs == a_rhs) {
            return;
        }
        if (a_lhs.is_object() && a_rhs.is_object()) {
            for (const auto& [key, value] : a_lhs.items()) {
                if (!a_rhs.contains(key)) {
                    std::cout << "    diff " << a_path << "." << key << ": missing on the re-serialized side\n";
                    --a_budget;
                } else {
                    PrintDiff(value, a_rhs.at(key), a_path + "." + key, a_budget);
                }
            }
            for (const auto& [key, value] : a_rhs.items()) {
                if (!a_lhs.contains(key)) {
                    std::cout << "    diff " << a_path << "." << key << ": extra key on the re-serialized side\n";
                    --a_budget;
                }
            }
            return;
        }
        if (a_lhs.is_array() && a_rhs.is_array()) {
            if (a_lhs.size() != a_rhs.size()) {
                std::cout << "    diff " << a_path << ": array size " << a_lhs.size()
                          << " vs " << a_rhs.size() << "\n";
                --a_budget;
                return;
            }
            for (std::size_t i = 0; i < a_lhs.size(); ++i) {
                PrintDiff(a_lhs[i], a_rhs[i], a_path + "[" + std::to_string(i) + "]", a_budget);
            }
            return;
        }
        std::cout << "    diff " << a_path << ": " << a_lhs.dump() << " vs " << a_rhs.dump() << "\n";
        --a_budget;
    }

    Json LoadJson(const fs::path& a_file)
    {
        std::ifstream stream(a_file, std::ios::binary);
        if (!stream) {
            throw std::runtime_error("cannot open " + a_file.string());
        }
        return Json::parse(stream);
    }

    bool IsPureAscii(const std::string& a_text)
    {
        for (const unsigned char ch : a_text) {
            if (ch > 0x7F) {
                return false;
            }
        }
        return true;
    }

    void TestRoundTrip(const std::vector<fs::path>& a_fixtures)
    {
        std::cout << "[1] round-trip self-test against real .jslot files\n";
        for (const auto& file : a_fixtures) {
            const std::string label = file.filename().string();
            try {
                const Json original     = LoadJson(file);
                const Preset preset     = Preset::Parse(original);
                const Json reserialized = preset.Serialize();
                const bool match        = (reserialized == original);
                Check(match, "round-trip MATCH: " + label);
                if (!match) {
                    int budget = 20;
                    PrintDiff(original, reserialized, "$", budget);
                }

                // Idempotence: parsing our own output must reproduce it.
                const Json second = Preset::Parse(reserialized).Serialize();
                Check(second == reserialized, "idempotent: " + label);
            } catch (const std::exception& e) {
                Check(false, label + " threw: " + std::string(e.what()));
            }
        }
    }

    void TestWriter()
    {
        std::cout << "[2] writer: minimal confirmed subset\n";

        WriterChoices choices;
        choices.headPartIdentifiers = {
            "Skyrim.esm|051623",  // FemaleHeadNord
            "Skyrim.esm|0E4DA4",  // FemaleBrowsHuman09
        };
        choices.hairColor             = 0x514D39;  // matches CLFM "Bright Blond"
        choices.headTextureIdentifier = "Skyrim.esm|03B522";
        choices.weight                = 42.0;
        choices.vanillaMorphs         = std::vector<double>(19, 0.0);
        choices.vanillaMorphs[7]      = 0.55;
        choices.facePresets           = { 1u, 4294967295u, 2u, 0u };
        choices.tints.push_back(TintLayer{
            0xFFC2ADDD,
            0,
            "Actors\\Character\\Character Assets\\TintMasks\\SkinTone.dds" });
        choices.version = ObservedVersionBlock();

        const Preset preset = BuildPreset(choices);
        const Json   tree   = preset.Serialize();

        // Every top-level key the writer emits must be part of the schema
        // mapped from real files - nothing invented.
        const std::vector<std::string> allowedTop = {
            "actor", "faceTextures", "headParts", "modNames", "mods", "morphs",
            "tintInfo", "version"
        };
        bool onlyMapped = true;
        for (const auto& [key, value] : tree.items()) {
            if (std::find(allowedTop.begin(), allowedTop.end(), key) == allowedTop.end()) {
                onlyMapped = false;
                std::cout << "    unexpected top-level key: " << key << "\n";
            }
        }
        Check(onlyMapped, "writer emits only schema-mapped top-level keys");
        Check(!tree.contains("bodyMorphs"), "writer does not emit bodyMorphs");
        Check(tree["morphs"]["custom"].is_null(), "writer emits custom: null (attested)");
        Check(tree["morphs"]["sculpt"].is_null(), "writer emits sculpt: null (attested)");
        Check(tree["morphs"]["sculptDivisor"] == 10000, "writer emits sculptDivisor 10000");
        Check(!tree["headParts"][0].contains("formId"),
            "writer never emits headParts[].formId (load-order dependent)");
        Check(!tree["headParts"][0].contains("type"), "writer never emits headParts[].type");
        Check(tree["modNames"] == Json::array({ "Skyrim.esm" }), "modNames derived, unique, sorted");
        Check(tree["mods"] == Json::array(), "mods emitted empty (attested by Riley.jslot)");
        Check(tree["morphs"]["default"]["morphs"].size() == 19, "19 vanilla morphs");
        Check(tree["morphs"]["default"]["presets"].size() == 4, "4 face presets");

        // Independent pin of the version constants against the values read
        // from the real files (the .jslot format notes section 2.8).
        Check(tree["version"]["formatVersion"] == 3 &&
              tree["version"]["runtimeVersion"] == 17039392 &&
              tree["version"]["signature"] == 1163086675 &&
              tree["version"]["skseVersion"] == 33685600,
            "version block matches the observed corpus constants");

        // Output text: parses back to the same tree, and stays pure ASCII.
        const std::string text = preset.ToText();
        Check(IsPureAscii(text), "writer output is pure ASCII");
        Check(Json::parse(text) == tree, "writer output text parses back equal");

        // D022: extended slider values become the attested morphs.custom
        // array shape ([{"name", "value"}] - "Nord Female 6-6.jslot").
        WriterChoices withCustom = choices;
        withCustom.customMorphs  = {
            { "CME_MouthWidth", 0.72 },
            { "EFM_Lip_Upper_Width", 3.0 },
        };
        const Json customTree = BuildPreset(withCustom).Serialize();
        const auto& custom    = customTree["morphs"]["custom"];
        Check(custom.is_array() && custom.size() == 2 &&
                  custom[0].size() == 2 &&
                  custom[0]["name"] == "CME_MouthWidth" &&
                  custom[0]["value"] == 0.72 &&
                  custom[1]["name"] == "EFM_Lip_Upper_Width" &&
                  custom[1]["value"] == 3.0,
            "writer emits morphs.custom in the attested {name, value} shape");
        const std::string customText = BuildPreset(withCustom).ToText();
        Check(IsPureAscii(customText) && Json::parse(customText) == customTree,
            "morphs.custom output stays ASCII and parses back equal");
        Check(Preset::Parse(customTree).Serialize() == customTree,
            "preset with morphs.custom round-trips");

        // Size guards.
        bool threw = false;
        try {
            WriterChoices bad  = choices;
            bad.vanillaMorphs  = std::vector<double>(18, 0.0);
            (void)BuildPreset(bad);
        } catch (const ParseError&) {
            threw = true;
        }
        Check(threw, "writer rejects a morph array that is not 19 long");
    }

    void TestResolvability()
    {
        std::cout << "[3] writer: resolvability gate (lesson L1)\n";

        CatalogIndex catalog;
        catalog.AddHeadPart("Skyrim.esm|051623");
        catalog.AddTextureSet("Skyrim.esm|03B522");

        WriterChoices choices;
        choices.headPartIdentifiers   = { "Skyrim.esm|051623" };
        choices.headTextureIdentifier = "Skyrim.esm|03B522";
        choices.version               = ObservedVersionBlock();

        const Preset good = BuildPreset(choices);
        Check(FindUnresolvedReferences(good, catalog).empty(),
            "fully installed references resolve");

        // Case-insensitivity on the plugin name (Windows file names).
        WriterChoices caseChoices = choices;
        caseChoices.headPartIdentifiers = { "SKYRIM.ESM|051623" };
        const Preset caseGood = BuildPreset(caseChoices);
        Check(FindUnresolvedReferences(caseGood, catalog).empty(),
            "resolution is case-insensitive");

        // The black-face scenario: a head part from a plugin that is not
        // installed must be caught, never silently emitted.
        WriterChoices badChoices = choices;
        badChoices.headPartIdentifiers.push_back("[dint999] HairPack02.esp|005302");
        const Preset bad        = BuildPreset(badChoices);
        const auto   unresolved = FindUnresolvedReferences(bad, catalog);
        Check(unresolved.size() == 1 &&
              unresolved[0] == "headPart: [dint999] HairPack02.esp|005302",
            "missing head part is reported by name");

        WriterChoices badTexture = choices;
        badTexture.headTextureIdentifier = "NotInstalled.esp|000123";
        const auto unresolvedTex =
            FindUnresolvedReferences(BuildPreset(badTexture), catalog);
        Check(unresolvedTex.size() == 1 &&
              unresolvedTex[0] == "headTexture: NotInstalled.esp|000123",
            "missing head texture is reported by name");
    }
}

int main(int a_argc, char** a_argv)
{
    const fs::path fixturesDir = (a_argc > 1) ? fs::path(a_argv[1]) : fs::path("tests/fixtures");

    std::vector<fs::path> fixtures;
    if (fs::is_directory(fixturesDir)) {
        for (const auto& entry : fs::directory_iterator(fixturesDir)) {
            if (entry.path().extension() == ".jslot") {
                fixtures.push_back(entry.path());
            }
        }
    }
    std::sort(fixtures.begin(), fixtures.end());

    std::cout << "jslot_tests - fixtures dir: " << fixturesDir.string()
              << " (" << fixtures.size() << " real .jslot files)\n";
    if (fixtures.size() < 2) {
        std::cout << "SKIP: round-trip needs at least two real .jslot files in the fixtures dir; "
                     "they are not redistributed here (see DEVELOPMENT.md). Writer and "
                     "resolvability checks still run.\n";
    } else {
        TestRoundTrip(fixtures);
    }
    TestWriter();
    TestResolvability();

    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES") << " (" << (g_checks - g_failures)
              << "/" << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}
