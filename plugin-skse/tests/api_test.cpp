// Offline tests for the plugin API's pure half (Api/ApiCore) and for the
// public header api/LikenessAPI.h. The engine half (Api/Api.cpp) is measured
// in game by the apiSelfTest probe.

// First on purpose: the public header must stand alone, with only the
// standard library in front of it.
#include "LikenessAPI.h"

#include "Api/ApiCore.h"
#include "Core/Jslot.h"
#include "Core/PresetNaming.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Json   = nlohmann::json;
using namespace Likeness;

namespace
{
    int g_failures = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    bool IsAscii(const std::string& a_text)
    {
        return std::all_of(a_text.begin(), a_text.end(),
            [](unsigned char c) { return c < 0x80; });
    }

    void WriteFile(const fs::path& a_path, const std::string& a_text)
    {
        fs::create_directories(a_path.parent_path());
        std::ofstream out(a_path, std::ios::binary | std::ios::trunc);
        out << a_text;
    }

    std::string ReadFile(const fs::path& a_path)
    {
        std::ifstream in(a_path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    // A payload shaped like what Applier::ApplySpecJsonNamed returns on success.
    Json SamplePayload()
    {
        return Json::parse(R"({
            "ok": true, "stage": "done", "message": "Saved as 'x' (100 bytes).",
            "race": "NordRace", "sex": "female", "weight": 40.0,
            "parts": [ {"slot":"eyes","editorID":"MarkarthEyesBlue","source":"keyword"},
                       {"slot":"hair","editorID":"HairFemale12","source":"race default"} ],
            "hairColor": {"name":"blond","rgb":"E0C060"},
            "morphs": [ {"i":3,"v":0.5} ],
            "customMorphs": [
                {"slider":"CME_NoseLength","v":0.2,"origin":"token","estimated":true,"atLimit":false},
                {"slider":"EFM_Cheek_Depth","v":0.5,"origin":"pack:core","estimated":false,"atLimit":true},
                {"slider":"CME_JawWidth","v":0.1,"origin":"pack:core","estimated":false,"atLimit":false} ],
            "tints": [ {"category":"skin","index":0,"argb":"FFAA8877"} ],
            "specWarnings": [],
            "notes": [ "race fallback: NordRace", "colors.hair: matched by name via alias 'x'",
                       "descriptor jaw: extended sliders not installed, vanilla morphs only" ],
            "rnamWarnings": [],
            "unresolved": [ {"attribute":"parts.scar","reason":"no scar installed"} ],
            "presetPath": "Data/SKSE/Plugins/CharGen/Presets/Likeness_Lifecast_3.jslot",
            "bytes": 100
        })");
    }
}

int main(int a_argc, char** a_argv)
{
    // ---------------------------------------------------------------- header
    std::cout << "[1] public header\n";
    {
        using R = LikenessAPI::SKSEMessages::RequestPluginInterface;
        Check(R::type == 0x4C4B4E31, "message type is the documented value");
        Check(sizeof(R) == 3 * sizeof(void*), "request struct is three pointer-sized fields");
        Check(LikenessAPI::PluginAPIVersion::Latest == LikenessAPI::PluginAPIVersion::v3,
            "Latest is v3");
        Check(static_cast<std::uint32_t>(LikenessAPI::PluginAPIVersion::v1) == 1 &&
                  static_cast<std::uint32_t>(LikenessAPI::PluginAPIVersion::v2) == 2 &&
                  static_cast<std::uint32_t>(LikenessAPI::PluginAPIVersion::v3) == 3,
            "v1, v2 and v3 keep their numbers");
        Check(std::string(LikenessAPI::kPluginName) == "Likeness", "plugin name");
    }

    // -------------------------------------------------------------- response
    std::cout << "[2] response JSON\n";
    {
        Api::Response response;
        response.id      = 7;
        response.ok      = true;
        response.summary = { "Race: Nord", std::string("caf\xC3\xA9") };
        response.preset  = "Likeness_Lifecast_7";
        response.approx  = { "x" };
        response.ms      = 12;
        const auto text  = Api::ToText(response);
        const auto json  = Json::parse(text);
        Check(IsAscii(text), "ASCII even when a name is not");
        Check(json.size() == 8, "exactly the seven v2 keys plus sections (v3)");
        for (const char* key : { "id", "ok", "why", "summary", "preset", "approx", "ms", "sections" }) {
            Check(json.contains(key), std::string("key ") + key);
        }
        Check(json["sections"].is_array() && json["sections"].empty(),
            "a hand-built response has sections = []");
        const auto failed = Json::parse(Api::ToText(Api::Failure(9, "unknown-id", 1)));
        Check(failed["ok"] == false && failed["sections"].is_array() && failed["sections"].empty() &&
                  failed["summary"].is_array() && failed["summary"].empty(),
            "a failure has sections = [] and summary = []");
        Check(json["id"] == 7 && json["ok"] == true && json["ms"] == 12, "values");
    }

    std::cout << "[3] response from the applier payload\n";
    {
        const auto ok = Api::FromApplierPayload(3, SamplePayload(), "Likeness_Lifecast_3", 5);
        Check(ok.ok && ok.why.empty(), "ok payload -> ok response");
        Check(ok.preset == "Likeness_Lifecast_3", "preset is a bare name");
        Check(!ok.summary.empty() && ok.summary[0].find("NordRace") != std::string::npos,
            "first summary line names the race");
        Check(std::any_of(ok.summary.begin(), ok.summary.end(),
                  [](const std::string& s) { return s.find("MarkarthEyesBlue") != std::string::npos; }),
            "parts appear in the summary");
        Check(ok.approx.size() == 5,
            "approx = 1 unresolved + 2 estimate notes (not the alias note) + 2 marked sliders");
        Check(std::any_of(ok.approx.begin(), ok.approx.end(),
                  [](const std::string& s) { return s == "shape.CME_NoseLength: estimated by name"; }),
            "an estimated slider is approx, by its mark");
        Check(std::any_of(ok.approx.begin(), ok.approx.end(),
                  [](const std::string& s) { return s == "shape.EFM_Cheek_Depth: at limit"; }),
            "a slider at its limit is approx, by its mark");
        Check(std::none_of(ok.approx.begin(), ok.approx.end(),
                  [](const std::string& s) { return s.find("CME_JawWidth") != std::string::npos; }),
            "an unmarked slider is not approx");
        Check(std::any_of(ok.approx.begin(), ok.approx.end(),
                  [](const std::string& s) { return s.find("parts.scar") != std::string::npos; }),
            "unresolved item is approx");

        const auto bad = Api::FromApplierPayload(4,
            Json::parse(R"J({"ok":false,"stage":"gate","message":"1 unresolved reference(s)"})J"),
            "x", 1);
        Check(!bad.ok && bad.why == "gate: 1 unresolved reference(s)" && bad.preset.empty(),
            "failure payload -> why from stage and message, no preset");
        const auto junk = Api::FromApplierPayload(5, Json::array(), "x", 1);
        Check(!junk.ok && !junk.why.empty(), "non-object payload fails without throwing");

        Check(Api::IsApproxNote("Race fallback: NordRace"), "fallback is approx (any case)");
        Check(Api::IsApproxNote("colors.hair: matched by nearest RGB"), "nearest RGB is approx");
        Check(!Api::IsApproxNote("identity.race: 'x' matched by name via alias 'y'"),
            "an alias match is not approx");
    }

    // --------------------------------------------------------------- naming
    std::cout << "[4] preset names\n";
    {
        Check(Api::PresetNameFor(1) == "Likeness_Lifecast_1", "id 1");
        Check(Api::PresetNameFor(16) == "Likeness_Lifecast_16", "id 16");
        Check(Api::PresetNameFor(17) == "Likeness_Lifecast_1", "id 17 wraps the ring");
        bool stable = true;
        std::set<std::string> names;
        for (std::uint32_t id = 1; id <= 40; ++id) {
            const auto name = Api::PresetNameFor(id);
            stable = stable && PresetNaming::Sanitize(name) == name;
            names.insert(name);
        }
        Check(stable, "the sanitizer leaves every ring name alone (the file is named as answered)");
        Check(names.size() == Api::kPresetRing, "the ring holds exactly kPresetRing names");
    }

    // ------------------------------------------------------------ round trip
    std::cout << "[5] writer round-trip on written text\n";
    {
        Jslot::WriterChoices choices;
        choices.version             = Jslot::ObservedVersionBlock();
        choices.weight              = 40.0;
        choices.headPartIdentifiers = { "Skyrim.esm|0001A2B3" };
        choices.vanillaMorphs.assign(19, 0.0);
        choices.facePresets.assign(4, 0xFFFFFFFFu);
        const auto text = Jslot::BuildPreset(choices).ToText();
        const auto problem = Api::VerifyJslotRoundTrip(text);
        Check(problem.empty(), "a preset the writer just built round-trips" +
                                   (problem.empty() ? std::string() : (": " + problem)));
        Check(!Api::VerifyJslotRoundTrip("{ not json").empty(), "garbage is refused");
        Check(!Api::VerifyJslotRoundTrip("[]").empty(), "wrong shape is refused");

        const fs::path fixtures = (a_argc > 1) ? fs::path(a_argv[1]) : fs::path("tests/fixtures");
        int seen = 0;
        bool all = true;
        if (fs::is_directory(fixtures)) {
            for (const auto& entry : fs::directory_iterator(fixtures)) {
                if (entry.path().extension() == ".jslot") {
                    ++seen;
                    all = all && Api::VerifyJslotRoundTrip(ReadFile(entry.path())).empty();
                }
            }
        }
        if (seen == 0) {
            std::cout << "  SKIP  real RaceMenu fixtures not on disk (D063)\n";
        } else {
            Check(all, std::to_string(seen) + " real .jslot fixture(s) round-trip");
        }
    }

    // -------------------------------------------------------------- settings
    std::cout << "[6] settings schema\n";
    {
        const auto schema = Api::Settings::SchemaJson();
        const std::set<std::string> types = { "bool", "int", "float", "enum", "text", "secret" };
        bool wellFormed = schema.is_array() && !schema.empty();
        bool enumsHaveOptions = true;
        bool asciiLabels = true;
        std::set<std::string> keys;
        for (const auto& item : schema) {
            wellFormed = wellFormed && item.contains("key") && item.contains("type") &&
                         item.contains("label") && item.contains("options") &&
                         item.contains("default") && item.contains("restart") &&
                         types.contains(item["type"].get<std::string>());
            if (item["type"] == "enum") {
                enumsHaveOptions = enumsHaveOptions && !item["options"].empty();
            }
            asciiLabels = asciiLabels && IsAscii(item.dump());
            keys.insert(item["key"].get<std::string>());
        }
        Check(wellFormed, "every entry has key,type,label,options,default,restart and a legal type");
        Check(enumsHaveOptions, "every enum lists its options");
        Check(asciiLabels, "schema is ASCII");
        Check(keys.size() == schema.size(), "keys are unique");
        Check(keys.contains("parserApiKey") && keys.contains("panel") && keys.contains("overlayHotkey"),
            "the keys the contract names are there");
        const auto apiKey = std::find_if(schema.begin(), schema.end(),
            [](const Json& j) { return j["key"] == "parserApiKey"; });
        Check(apiKey != schema.end() && (*apiKey)["type"] == "secret", "parserApiKey is a secret");
    }

    std::cout << "[7] secret never leaves\n";
    {
        const Json effective = Json::parse(R"({"parserApiKey":"sk-VERY-SECRET","parserMode":"llm"})");
        const auto got = Api::Settings::GetJson(effective);
        const auto text = got.dump();
        Check(got["parserApiKey"] == "set", "a set secret reads \"set\"");
        Check(text.find("VERY-SECRET") == std::string::npos, "the value is nowhere in the output");
        Check(Api::Settings::GetJson(Json::object())["parserApiKey"] == "unset", "absent reads \"unset\"");
        Check(Api::Settings::GetJson(Json::parse(R"({"parserApiKey":""})"))["parserApiKey"] == "unset",
            "empty reads \"unset\"");
        Check(got["parserMode"] == "llm", "other keys carry their value");
        Check(Api::Settings::GetJson(Json::object())["parserTimeoutMs"] == 180000, "defaults fill missing keys");
    }

    std::cout << "[8] value validation\n";
    {
        std::string err;
        const auto conv = [&](const char* key, const char* value) {
            err.clear();
            return Api::Settings::Convert(key, value, err);
        };
        Check(conv("parserAllowExternal", "true") == Json(true), "bool true");
        Check(conv("parserAllowExternal", "0") == Json(false), "bool 0");
        Check(!conv("parserAllowExternal", "yes") && !err.empty(), "bool rejects yes");
        Check(conv("parserTimeoutMs", "5000") == Json(5000), "int in range");
        Check(!conv("parserTimeoutMs", "10"), "int below range");
        Check(!conv("parserTimeoutMs", "99999999"), "int above range");
        Check(!conv("parserTimeoutMs", "12ab"), "int with trailing junk");
        Check(!conv("parserTimeoutMs", ""), "empty int");
        Check(conv("panel", "standalone") == Json("standalone"), "enum member");
        Check(!conv("panel", "floating"), "enum non-member");
        Check(conv("overlayHotkey", "F10").has_value(), "hotkey: a real key name");
        Check(!conv("overlayHotkey", "NotAKey"), "hotkey: a bad name");
        Check(conv("parserApiKey", "").has_value(), "an empty secret clears it");
        Check(!conv("parserModel", "a\nb"), "control character in text");
        Check(!conv("parserModel", std::string(600, 'a').c_str()), "text over 512");
        Check(!conv("noSuchKey", "1") && err == "unknown key", "unknown key");
    }

    std::cout << "[9] settings store\n";
    {
        const fs::path dir = fs::temp_directory_path() / "likeness_api_tests";
        fs::remove_all(dir);
        const auto config  = (dir / "Likeness.jsonc").string();
        const auto overlay = (dir / "Likeness.settings.json").string();

        auto none = Api::Settings::LoadEffective(config, overlay);
        Check(!none.anyFile && none.error.empty(), "no file at all");

        WriteFile(config,
            "{\n  // comment\n  \"parserMode\": \"rules\",\n  \"parserTimeoutMs\": 1234,\n"
            "  \"overlayHotkey\": \"Numpad2\"\n}\n");
        auto base = Api::Settings::LoadEffective(config, overlay);
        Check(base.anyFile && base.root["parserTimeoutMs"] == 1234, "the .jsonc with comments loads");

        std::string err;
        Check(Api::Settings::Set(overlay, "parserMode", "llm", err), "Set writes");
        Check(Api::Settings::Set(overlay, "parserApiKey", "sk-ABC", err), "Set a secret");
        auto both = Api::Settings::LoadEffective(config, overlay);
        Check(both.root["parserMode"] == "llm", "the overlay wins over the .jsonc");
        Check(both.root["parserTimeoutMs"] == 1234, "keys only in the .jsonc stay");
        Check(Api::Settings::GetJson(both.root)["parserApiKey"] == "set", "the written secret reads \"set\"");
        const auto jsoncText = ReadFile(config);
        Check(jsoncText.find("// comment") != std::string::npos, "the .jsonc and its comments are untouched");
        Check(!fs::exists(overlay + ".tmp"), "no temporary file is left behind");

        const auto before = ReadFile(overlay);
        Check(!Api::Settings::Set(overlay, "parserTimeoutMs", "nope", err) && !err.empty(), "a bad value is refused");
        Check(ReadFile(overlay) == before, "a refused Set leaves the file byte-identical");

        WriteFile(overlay, "{ broken");
        std::string err2;
        Check(!Api::Settings::Set(overlay, "parserMode", "rules", err2), "an unreadable overlay is not overwritten");
        Check(ReadFile(overlay) == "{ broken", "and stays as the player left it");
        auto broken = Api::Settings::LoadEffective(config, overlay);
        Check(!broken.error.empty() && broken.root["parserMode"] == "rules",
            "a broken overlay is reported and the .jsonc still applies");
        fs::remove_all(dir);
    }

    // -------------------------------------------------------- vtable layout
    // K10b E5: version 2 only APPENDED GetHotkey(). A consumer built on the
    // v1 header calls through a table with the v1 slots in this order; if
    // any v1 method moved, one of these calls would land on another method.
    std::cout << "[10] interface layout: v1 slots unmoved, GetHotkey appended\n";
    {
        std::vector<std::string> called;

        // The v1 interface exactly as the tagged header declared it
        // (api-v1): same order, same signatures. Not derived from the new
        // header on purpose - it is the fixed reference.
        class V1Mirror
        {
        public:
            virtual LikenessAPI::PluginAPIVersion GetPluginAPIVersion() = 0;
            virtual const char* GetLikenessVersion() = 0;
            virtual bool IsReady() = 0;
            virtual bool RegisterHost(LikenessAPI::IHost* a_host) = 0;
            virtual std::uint32_t Generate(const char* a_text,
                LikenessAPI::ResultCallback a_callback, void* a_user) = 0;
            virtual std::uint32_t Refine(std::uint32_t a_previousId, const char* a_text,
                LikenessAPI::ResultCallback a_callback, void* a_user) = 0;
            virtual std::uint32_t Random(LikenessAPI::ResultCallback a_callback, void* a_user) = 0;
            virtual bool Cancel(std::uint32_t a_id) = 0;
            virtual const char* SettingsSchema() = 0;
            virtual const char* SettingsGet() = 0;
            virtual bool SettingsSet(const char* a_key, const char* a_value) = 0;
            virtual const char* SettingsLastError() = 0;
        };

        class Fake final : public LikenessAPI::IPluginInterface
        {
        public:
            explicit Fake(std::vector<std::string>& a_log) : log(a_log) {}
            LikenessAPI::PluginAPIVersion GetPluginAPIVersion() override
            { log.push_back("GetPluginAPIVersion"); return LikenessAPI::PluginAPIVersion::v2; }
            const char* GetLikenessVersion() override { log.push_back("GetLikenessVersion"); return "x"; }
            bool IsReady() override { log.push_back("IsReady"); return true; }
            bool RegisterHost(LikenessAPI::IHost*) override { log.push_back("RegisterHost"); return true; }
            std::uint32_t Generate(const char*, LikenessAPI::ResultCallback, void*) override
            { log.push_back("Generate"); return 11; }
            std::uint32_t Refine(std::uint32_t, const char*, LikenessAPI::ResultCallback, void*) override
            { log.push_back("Refine"); return 12; }
            std::uint32_t Random(LikenessAPI::ResultCallback, void*) override
            { log.push_back("Random"); return 13; }
            bool Cancel(std::uint32_t) override { log.push_back("Cancel"); return true; }
            const char* SettingsSchema() override { log.push_back("SettingsSchema"); return "s"; }
            const char* SettingsGet() override { log.push_back("SettingsGet"); return "g"; }
            bool SettingsSet(const char*, const char*) override { log.push_back("SettingsSet"); return true; }
            const char* SettingsLastError() override { log.push_back("SettingsLastError"); return "e"; }
            bool GetHotkey(std::uint32_t* a_scancode, std::uint32_t* a_modifiers) override
            {
                log.push_back("GetHotkey");
                if (a_scancode) { *a_scancode = 80; }
                if (a_modifiers) { *a_modifiers = 0; }
                return a_scancode != nullptr;
            }
            std::uint32_t Parse(const char*, LikenessAPI::ResultCallback, void*) override
            { log.push_back("Parse"); return 21; }
            std::uint32_t GenerateFromSpec(const char*, LikenessAPI::ResultCallback, void*) override
            { log.push_back("GenerateFromSpec"); return 22; }
            std::uint32_t Next(std::uint32_t a_id, const char* a_slot, LikenessAPI::ResultCallback,
                void*) override
            {
                log.push_back(std::string("Next ") + std::to_string(a_id) + " " + (a_slot ? a_slot : ""));
                return 23;
            }
            std::vector<std::string>& log;
        };

        Fake fake(called);
        auto* asV1 = reinterpret_cast<V1Mirror*>(static_cast<LikenessAPI::IPluginInterface*>(&fake));
        asV1->GetPluginAPIVersion();
        asV1->GetLikenessVersion();
        asV1->IsReady();
        asV1->RegisterHost(nullptr);
        asV1->Generate(nullptr, nullptr, nullptr);
        asV1->Refine(0, nullptr, nullptr, nullptr);
        asV1->Random(nullptr, nullptr);
        asV1->Cancel(0);
        asV1->SettingsSchema();
        asV1->SettingsGet();
        asV1->SettingsSet(nullptr, nullptr);
        asV1->SettingsLastError();
        const std::vector<std::string> expected = {
            "GetPluginAPIVersion", "GetLikenessVersion", "IsReady", "RegisterHost", "Generate",
            "Refine", "Random", "Cancel", "SettingsSchema", "SettingsGet", "SettingsSet",
            "SettingsLastError" };
        Check(called == expected, "every v1 slot still reaches its own method, in the v1 order");

        called.clear();
        std::uint32_t scancode = 0;
        std::uint32_t modifiers = 0xFF;
        LikenessAPI::IPluginInterface& api = fake;
        Check(api.GetHotkey(&scancode, &modifiers) && scancode == 80 && modifiers == 0,
            "GetHotkey(scancode, modifiers) reaches its method and writes both");
        Check(!api.GetHotkey(nullptr, nullptr), "GetHotkey with no output pointer is false");
        Check(called.size() == 2 && called[0] == "GetHotkey", "GetHotkey is one slot");

        // K10l: version 3 appended three slots after GetHotkey. A consumer
        // built on the v2 header (the Lifecast 1.7) calls through the v2
        // table; the mirror is the v2 interface exactly as that header has it.
        class V2Mirror : public V1Mirror
        {
        public:
            virtual bool GetHotkey(std::uint32_t* a_scancode, std::uint32_t* a_modifiers) = 0;
        };
        called.clear();
        auto* asV2 = reinterpret_cast<V2Mirror*>(static_cast<LikenessAPI::IPluginInterface*>(&fake));
        asV2->GetPluginAPIVersion();
        asV2->Generate(nullptr, nullptr, nullptr);
        asV2->Refine(0, nullptr, nullptr, nullptr);
        asV2->Random(nullptr, nullptr);
        asV2->Cancel(0);
        asV2->SettingsLastError();
        asV2->GetHotkey(&scancode, &modifiers);
        Check(called == std::vector<std::string>{ "GetPluginAPIVersion", "Generate", "Refine", "Random",
                            "Cancel", "SettingsLastError", "GetHotkey" },
            "every v2 slot still reaches its own method (the Lifecast 1.7 table)");

        called.clear();
        Check(api.Parse("x", nullptr, nullptr) == 21, "Parse reaches its method");
        Check(api.GenerateFromSpec("{}", nullptr, nullptr) == 22, "GenerateFromSpec reaches its method");
        Check(api.Next(7, "hair", nullptr, nullptr) == 23, "Next reaches its method with its arguments");
        Check(called == std::vector<std::string>{ "Parse", "GenerateFromSpec", "Next 7 hair" },
            "the three v3 methods are one slot each, after GetHotkey");
    }

    std::cout << "[11] listener plan (D108)\n";
    {
        const auto has = [](const Api::ListenerPlan& a_plan, const char* a_sender) {
            return std::find(a_plan.senders.begin(), a_plan.senders.end(), a_sender) !=
                   a_plan.senders.end();
        };
        const auto lower = [](std::string a_text) {
            for (auto& c : a_text) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return a_text;
        };
        const auto absent  = Api::PlanListeners(false);
        const auto present = Api::PlanListeners(true);
        Check(!has(absent, "Lifecast"), "Lifecast absent: no listener asked for it (no CommonLib error)");
        Check(has(present, "Lifecast"), "Lifecast loaded: its listener is registered");
        Check(has(absent, "Likeness") && has(present, "Likeness"),
            "the self-test listener ('Likeness') is registered either way");
        Check(absent.senders.size() == 1 && present.senders.size() == 2, "nothing else is listened to");
        Check(absent.line != present.line && !absent.line.empty() && !present.line.empty(),
            "one line for each case, and they differ");
        Check(absent.line.find("not installed") != std::string::npos &&
                  absent.line.find("standalone") != std::string::npos,
            "the absent line says not installed and standalone panel");
        bool calm = true;
        for (const auto* line : { &absent.line, &present.line }) {
            const auto l = lower(*line);
            calm = calm && IsAscii(*line) && l.find("error") == std::string::npos &&
                   l.find("fail") == std::string::npos && l.find("warn") == std::string::npos;
        }
        Check(calm, "both lines are ASCII and say no error, fail or warn");
    }

    // K10l E3: the v2 lists, byte for byte as the v2 code wrote them for the
    // same payload. The literals were measured on the K10h code (3ea8971)
    // before version 3 was written; a change here breaks a v2 reader.
    std::cout << "[12] v2 summary and approx unchanged, byte for byte\n";
    {
        const auto r = Api::FromApplierPayload(3, SamplePayload(), "Likeness_Lifecast_3", 5);
        const std::string summary = Json(r.summary).dump(-1, ' ', true);
        const std::string approx  = Json(r.approx).dump(-1, ' ', true);
        Check(summary ==
                  R"J(["Race: NordRace, female, weight 40","eyes: MarkarthEyesBlue","hair: HairFemale12",)J"
                  R"J("Hair color: blond (#E0C060)","1 face morph(s) set","1 tint layer(s)"])J",
            "summary is the v2 text: " + summary);
        Check(approx ==
                  R"J(["parts.scar: no scar installed","shape.CME_NoseLength: estimated by name",)J"
                  R"J("shape.EFM_Cheek_Depth: at limit","race fallback: NordRace",)J"
                  R"J("descriptor jaw: extended sliders not installed, vanilla morphs only"])J",
            "approx is the v2 text: " + approx);
        // The same request answered through ToText: the summary array in the
        // v3 text is the v2 bytes, whatever was appended around it.
        const auto text = Api::ToText(r);
        Check(text.find(R"J("summary":["Race: NordRace, female, weight 40","eyes: MarkarthEyesBlue",)J") !=
                  std::string::npos,
            "the summary bytes are unchanged inside the full v3 answer");
    }

    // ------------------------------------------------- version 3 (K10l)
    // A payload with what the resolver adds for the panel: ranked candidates
    // and the chosen index per part, removed slots and unmatched words.
    const auto rich = [] {
        auto payload = SamplePayload();
        payload["parts"] = Json::parse(R"J([
            {"slot":"eyes","editorID":"MarkarthEyesBlue","source":"keyword-match","chosen":1,
             "candidates":[{"editorID":"A","score":3},{"editorID":"MarkarthEyesBlue","score":2},
                           {"editorID":"C","score":1}]},
            {"slot":"hair","editorID":"HairFemale12","source":"race default","chosen":0,
             "candidates":[{"editorID":"HairFemale12","score":1}]},
            {"slot":"scar","editorID":"MarksFemaleHumanoid00NoGash","source":"blank","chosen":0,
             "candidates":[]} ])J");
        payload["unmatched"] = Json::parse(R"J(["w1","w2","w3","w4","w5","w6","w7","w8","w9"])J");
        return payload;
    }();

    std::cout << "[13] sections: the panel's result box, by section\n";
    {
        const auto r = Api::FromApplierPayload(3, rich, "Likeness_Lifecast_3", 5);
        const auto& s = r.sections;
        std::vector<std::string> keys;
        for (const auto& section : s) {
            keys.push_back(section.value("key", std::string()));
        }
        Check(keys == std::vector<std::string>{ "identity", "parts", "unmatched", "hairColor", "shape",
                          "extended", "tints", "notes", "unresolved", "preset" },
            "sections in the panel's order; empty lists (spec warnings, race validity) left out");
        bool shaped = true;
        for (const auto& section : s) {
            shaped = shaped && section.contains("title") && section.contains("tone") &&
                     section["lines"].is_array() && !section["lines"].empty();
        }
        Check(shaped, "each section has key, title, tone and at least one line");
        Check(s[0]["lines"][0] == "NordRace / female / weight 40", "identity line as the panel writes it");
        const auto& parts = s[1]["parts"];
        Check(parts.size() == 3, "one part entry per head part");
        Check(parts[0]["slot"] == "eyes" && parts[0]["chosen"] == 1 && parts[0]["candidates"] == 3 &&
                  parts[0]["hasNext"] == true,
            "eyes: chosen 1 of 3 candidates, has a next");
        Check(parts[1]["candidates"] == 1 && parts[1]["hasNext"] == false, "hair: one candidate, no next");
        Check(parts[2]["candidates"] == 0 && parts[2]["hasNext"] == false, "scar: no candidates, no next");
        Check(s[1]["lines"][0] == "eyes: MarkarthEyesBlue (keyword-match) match 2 of 3",
            "a part line with its count, as the panel shows it");
        Check(s[1]["lines"][2] == "scar: MarksFemaleHumanoid00NoGash (removed: the blank option)",
            "a removed slot reads as the panel says it");
        Check(s[2]["lines"].size() == 9 && s[2]["lines"][8] == "..." && s[2]["tone"] == "warn",
            "unmatched words: the first eight and an ellipsis, warn tone");
        Check(s[4]["lines"][0] == "jaw_narrow_wide = 0.5", "a face morph by its axis name");
        Check(s[5]["lines"].size() == 2, "extended sliders: only the marked ones");
        Check(s[8]["tone"] == "bad" && s[8]["lines"][0] == "parts.scar: no scar installed",
            "unresolved, bad tone");
        Check(s[9]["lines"][0] == "Likeness_Lifecast_3 (100 bytes)" && s[9]["tone"] == "good",
            "preset: the bare name and its size");
        Check(IsAscii(Api::ToText(r)), "the whole v3 answer is ASCII");

        const auto empty = Api::SectionsFromPayload(
            Json::parse(R"J({"ok":true,"race":"NordRace","sex":"male","weight":50})J"), "P");
        Check(empty.size() == 3 && empty[1]["lines"][0] == "none",
            "a bare result keeps identity, parts (none) and preset");
        const auto bad = Api::FromApplierPayload(4,
            Json::parse(R"J({"ok":false,"stage":"gate","message":"x"})J"), "x", 1);
        Check(bad.sections.is_array() && bad.sections.empty(), "a failed result has no sections");
    }

    std::cout << "[14] Next: the panel's rule on the remembered spec\n";
    {
        const auto choices = Api::PartChoicesFromPayload(rich);
        Check(choices.size() == 3 && choices[0].slot == "eyes" && choices[0].chosen == 1 &&
                  choices[0].count == 3,
            "what is remembered per part: slot, chosen, candidate count");
        const std::string spec = R"J({"spec":1,"parts":{"eyes":{"keywords":["blue"]}}})J";

        auto plan = Api::PlanNext(spec, choices, "eyes");
        auto next = Json::parse(plan.specJson.empty() ? "{}" : plan.specJson);
        Check(plan.why.empty() && plan.pick == 2 && next["parts"]["eyes"]["pick"] == 2 &&
                  next["parts"]["eyes"]["keywords"][0] == "blue",
            "Next moves chosen 1 -> pick 2 and keeps the slot's keywords");

        auto last = choices;
        last[0].chosen = 2;
        plan = Api::PlanNext(spec, last, "eyes");
        Check(plan.why.empty() && plan.pick == 0, "after the last candidate Next wraps to the first");

        plan = Api::PlanNext(R"J({"spec":1})J", choices, "eyes");
        next = Json::parse(plan.specJson.empty() ? "{}" : plan.specJson);
        Check(plan.why.empty() && next["parts"]["eyes"]["pick"] == 2,
            "a spec without parts gets parts.<slot>.pick");

        plan = Api::PlanNext(spec, choices, "hair");
        Check(plan.why == "no-next" && plan.specJson.empty(), "one candidate: why=no-next, nothing to write");
        plan = Api::PlanNext(spec, choices, "scar");
        Check(plan.why == "no-next", "no candidates (a removed slot): why=no-next");
        plan = Api::PlanNext(spec, choices, "brows");
        Check(plan.why == "unknown-slot", "a slot the answer does not have: why=unknown-slot");
        plan = Api::PlanNext(spec, choices, "");
        Check(plan.why == "unknown-slot", "an empty slot: why=unknown-slot");
        plan = Api::PlanNext("{ broken", choices, "eyes");
        Check(plan.why == "invalid-spec", "a remembered spec that is not JSON: why=invalid-spec");

        // K10q (D133): a slot asked to show ("with a scar") walks its list
        // with Next, and the show sign stays in the spec.
        const std::vector<Api::PartChoice> shown{ { "scar", 0, 2 } };
        plan = Api::PlanNext(R"J({"spec":1,"parts":{"scar":{"show":true}}})J", shown, "scar");
        next = Json::parse(plan.specJson.empty() ? "{}" : plan.specJson);
        Check(plan.why.empty() && plan.pick == 1 && next["parts"]["scar"]["pick"] == 1 &&
                  next["parts"]["scar"]["show"] == true,
            "Next on a shown scar writes pick 1 and keeps show:true");
    }

    std::cout << "[15] GenerateFromSpec: what counts as a spec\n";
    {
        Check(Api::CheckSpecText(R"J({"spec":1})J").empty(), "a JSON object is accepted");
        Check(Api::CheckSpecText("{ not json") == "invalid-spec", "text that is not JSON: why=invalid-spec");
        Check(Api::CheckSpecText("[1,2]") == "invalid-spec", "a JSON array: why=invalid-spec");
        Check(Api::CheckSpecText("\"spec\"") == "invalid-spec", "a JSON string: why=invalid-spec");
        Check(Api::CheckSpecText("") == "invalid-spec", "empty text is not a spec");
    }

    std::cout << "[16] the Parse answer\n";
    {
        Api::ParseResponse response;
        response.id    = 4;
        response.ok    = true;
        response.mode  = "rules";
        response.spec  = "{\n  \"spec\": 1\n}";
        response.notes = { "race: nord", std::string("caf\xC3\xA9") };
        response.ms    = 2;
        const auto text = Api::ToText(response);
        const auto json = Json::parse(text);
        Check(json.size() == 7, "exactly seven keys");
        for (const char* key : { "id", "ok", "why", "mode", "spec", "notes", "ms" }) {
            Check(json.contains(key), std::string("key ") + key);
        }
        Check(json["spec"].is_string() && json["spec"] == "{\n  \"spec\": 1\n}",
            "spec is the parser's text, unchanged");
        Check(!json.contains("preset") && !json.contains("sections"), "a parse answer names no preset");
        Check(IsAscii(text), "ASCII even when a note is not");
        const auto failed = Json::parse(Api::ToText(Api::ParseFailure(5, "empty-text", 0)));
        Check(failed["ok"] == false && failed["why"] == "empty-text" && failed["spec"] == "" &&
                  failed["notes"].empty(),
            "a failed parse: why, empty spec, no notes");
    }

    std::cout << "[17] the panel: sections in its result, Next through PlanNext (K10m, B21)\n";
    {
        const auto panel = Api::PanelResultFromPayload(rich.dump());
        const auto sent  = Json::parse(panel.text);
        const auto api   = Api::SectionsFromPayload(rich, "Data/SKSE/Plugins/CharGen/Presets/Likeness_Lifecast_3.jslot");
        Check(sent["sections"] == api, "the page gets the API's sections, the preset by its path");
        auto withoutSections = sent;
        withoutSections.erase("sections");
        Check(withoutSections == rich, "the rest of the payload goes to the page unchanged");
        Check(sent["sections"].back()["lines"][0] ==
                  "Data/SKSE/Plugins/CharGen/Presets/Likeness_Lifecast_3.jslot (100 bytes)",
            "preset line: the path and size, as the panel showed it");
        Check(panel.parts && panel.parts->size() == 3 && (*panel.parts)[0].slot == "eyes" &&
                  (*panel.parts)[0].chosen == 1 && (*panel.parts)[0].count == 3,
            "an ok result hands over its part choices");
        Check(IsAscii(panel.text), "the page payload is ASCII");

        const auto exists = Api::PanelResultFromPayload(
            R"J({"ok":false,"stage":"exists","name":"Astrid","message":"m"})J");
        const auto existsJson = Json::parse(exists.text);
        Check(!exists.parts && existsJson["stage"] == "exists" && existsJson["name"] == "Astrid" &&
                  existsJson["sections"].empty(),
            "a failed result: no choices (the Next on screen stays), sections []");
        const auto garbage = Api::PanelResultFromPayload("not json");
        Check(garbage.text == "not json" && !garbage.parts, "a payload that is not JSON passes as it came");

        const std::string spec = R"J({"spec":1,"parts":{"eyes":{"keywords":["blue"]}}})J";
        const auto envelope = [&](const std::string& a_slot) {
            return Json{ { "spec", spec }, { "slot", a_slot } }.dump();
        };
        auto answer = Json::parse(Api::PanelNext(envelope("eyes"), *panel.parts));
        const auto plan = Api::PlanNext(spec, *panel.parts, "eyes");
        Check(answer["ok"] == true && answer["why"] == "" && answer["slot"] == "eyes" &&
                  answer["pick"] == 2 && answer["spec"] == plan.specJson,
            "Next: ok, pick 2, the spec PlanNext wrote");
        answer = Json::parse(Api::PanelNext(envelope("hair"), *panel.parts));
        Check(answer["ok"] == false && answer["why"] == "no-next" && answer["spec"] == "",
            "Next on a part with one candidate: no-next, no spec");
        answer = Json::parse(Api::PanelNext(envelope("eyes"), {}));
        Check(answer["why"] == "unknown-slot", "Next before any result: unknown-slot");
        answer = Json::parse(Api::PanelNext("garbage", *panel.parts));
        Check(answer["ok"] == false && answer["why"] == "unknown-slot",
            "an envelope that is not JSON names no slot");
    }

    std::cout << (g_failures == 0 ? "\nALL PASSED\n" : "\nFAILURES: ") ;
    if (g_failures) {
        std::cout << g_failures << "\n";
    }
    return g_failures == 0 ? 0 : 1;
}
