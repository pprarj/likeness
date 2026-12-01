#include "Api/ApiCore.h"

#include "Core/Jslot.h"
#include "Core/KeyNames.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace Likeness::Api
{
    // ----------------------------------------------------------- response

    std::string ToText(const Response& a_response)
    {
        Json out;
        out["id"]      = a_response.id;
        out["ok"]      = a_response.ok;
        out["why"]     = a_response.why;
        out["summary"] = a_response.summary;
        out["preset"]  = a_response.preset;
        out["approx"]  = a_response.approx;
        out["ms"]      = a_response.ms;
        out["sections"] = a_response.sections.is_array() ? a_response.sections : Json::array();
        // ensure_ascii: the contract promises ASCII, whatever a catalog name holds.
        return out.dump(-1, ' ', true, Json::error_handler_t::replace);
    }

    std::string ToText(const ParseResponse& a_response)
    {
        Json out;
        out["id"]    = a_response.id;
        out["ok"]    = a_response.ok;
        out["why"]   = a_response.why;
        out["mode"]  = a_response.mode;
        out["spec"]  = a_response.spec;
        out["notes"] = a_response.notes;
        out["ms"]    = a_response.ms;
        return out.dump(-1, ' ', true, Json::error_handler_t::replace);
    }

    ParseResponse ParseFailure(std::uint32_t a_id, const std::string& a_why, long long a_ms)
    {
        ParseResponse response;
        response.id  = a_id;
        response.ok  = false;
        response.why = a_why;
        response.ms  = a_ms;
        return response;
    }

    Response Failure(std::uint32_t a_id, const std::string& a_why, long long a_ms)
    {
        Response response;
        response.id  = a_id;
        response.ok  = false;
        response.why = a_why;
        response.ms  = a_ms;
        return response;
    }

    bool IsApproxNote(const std::string& a_note)
    {
        // Wording of the resolver's notes (Resolver.cpp) that mean "this is a
        // stand-in, not what was asked". Matched by substring, lowercase.
        static constexpr const char* kMarkers[] = {
            "fallback",
            "falling back",
            "nearest rgb",
            "not installed",
            "sex default",
            "dropped",
        };
        std::string lower = a_note;
        std::transform(lower.begin(), lower.end(), lower.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return std::any_of(std::begin(kMarkers), std::end(kMarkers),
            [&](const char* marker) { return lower.find(marker) != std::string::npos; });
    }

    namespace
    {
        std::string Str(const Json& a_object, const char* a_key)
        {
            const auto it = a_object.find(a_key);
            return (it != a_object.end() && it->is_string()) ? it->get<std::string>() : std::string();
        }
    }

    Response FromApplierPayload(std::uint32_t a_id, const Json& a_payload,
        const std::string& a_presetName, long long a_ms)
    {
        if (!a_payload.is_object() || !a_payload.value("ok", false)) {
            const auto message = a_payload.is_object() ? Str(a_payload, "message") : std::string();
            const auto stage   = a_payload.is_object() ? Str(a_payload, "stage") : std::string();
            return Failure(a_id,
                message.empty() ? std::string("pipeline failed") :
                                  (stage.empty() ? message : stage + ": " + message),
                a_ms);
        }

        Response response;
        response.id     = a_id;
        response.ok     = true;
        response.preset = a_presetName;
        response.ms     = a_ms;

        response.summary.push_back(std::format("Race: {}, {}, weight {:.0f}",
            Str(a_payload, "race"), Str(a_payload, "sex"), a_payload.value("weight", 0.0)));

        if (const auto parts = a_payload.find("parts"); parts != a_payload.end() && parts->is_array()) {
            for (const auto& part : *parts) {
                response.summary.push_back(
                    std::format("{}: {}", Str(part, "slot"), Str(part, "editorID")));
            }
        }
        if (const auto hair = a_payload.find("hairColor"); hair != a_payload.end() && hair->is_object()) {
            response.summary.push_back(std::format("Hair color: {} (#{})",
                Str(*hair, "name"), Str(*hair, "rgb")));
        }
        const auto count = [&](const char* key) -> std::size_t {
            const auto it = a_payload.find(key);
            return (it != a_payload.end() && it->is_array()) ? it->size() : 0;
        };
        if (count("morphs") > 0) {
            response.summary.push_back(std::format("{} face morph(s) set", count("morphs")));
        }
        if (count("tints") > 0) {
            response.summary.push_back(std::format("{} tint layer(s)", count("tints")));
        }

        if (const auto unresolved = a_payload.find("unresolved");
            unresolved != a_payload.end() && unresolved->is_array()) {
            for (const auto& item : *unresolved) {
                response.approx.push_back(std::format("{}: {}",
                    Str(item, "attribute"), Str(item, "reason")));
            }
        }
        // Extended sliders the resolver marked (K5 E4): guessed by name tokens
        // or saturated at the limit. The mark is a field, not note wording.
        if (const auto morphs = a_payload.find("customMorphs");
            morphs != a_payload.end() && morphs->is_array()) {
            for (const auto& morph : *morphs) {
                if (!morph.is_object()) {
                    continue;
                }
                const bool estimated = morph.value("estimated", false);
                const bool atLimit   = morph.value("atLimit", false);
                if (estimated || atLimit) {
                    response.approx.push_back(std::format("shape.{}: {}", Str(morph, "slider"),
                        estimated && atLimit ? "estimated by name, at limit"
                        : estimated          ? "estimated by name"
                                             : "at limit"));
                }
            }
        }
        if (const auto notes = a_payload.find("notes"); notes != a_payload.end() && notes->is_array()) {
            for (const auto& note : *notes) {
                if (note.is_string() && IsApproxNote(note.get<std::string>())) {
                    response.approx.push_back(note.get<std::string>());
                }
            }
        }
        // Version 3: appended; summary and approx above are the v2 lists.
        response.sections = SectionsFromPayload(a_payload, a_presetName);
        return response;
    }

    // ------------------------------------------------- version 3 (K10l)

    namespace
    {
        // The vanilla face morph axes, in payload index order (the panel's
        // AXIS_NAMES list).
        constexpr const char* kAxisNames[] = {
            "nose_long_short", "nose_up_down", "jaw_up_down", "jaw_narrow_wide",
            "jaw_forward_back", "cheeks_up_down", "cheeks_forward_back", "eyes_up_down",
            "eyes_in_out", "brows_up_down", "brows_in_out", "brows_forward_back",
            "lips_up_down", "lips_in_out", "chin_narrow_wide", "chin_up_down",
            "chin_underbite_overbite", "eyes_forward_back"
        };

        // A JSON value as the panel prints it: a string as it is, a number in
        // its shortest form (40, 0.5), anything else as compact JSON.
        std::string Text(const Json& a_value)
        {
            if (a_value.is_string()) {
                return a_value.get<std::string>();
            }
            if (a_value.is_number_integer()) {
                return std::to_string(a_value.get<long long>());
            }
            if (a_value.is_number_float()) {
                return std::format("{}", a_value.get<double>());
            }
            if (a_value.is_null()) {
                return {};
            }
            return a_value.dump();
        }

        std::string Field(const Json& a_object, const char* a_key)
        {
            if (!a_object.is_object()) {
                return {};
            }
            const auto it = a_object.find(a_key);
            return it == a_object.end() ? std::string() : Text(*it);
        }

        const Json& Array(const Json& a_object, const char* a_key)
        {
            static const Json kEmpty = Json::array();
            if (!a_object.is_object()) {
                return kEmpty;
            }
            const auto it = a_object.find(a_key);
            return (it != a_object.end() && it->is_array()) ? *it : kEmpty;
        }

        int Int(const Json& a_object, const char* a_key)
        {
            if (!a_object.is_object()) {
                return 0;
            }
            const auto it = a_object.find(a_key);
            return (it != a_object.end() && it->is_number_integer()) ? it->get<int>() : 0;
        }

        Json Section(const char* a_key, const char* a_title, const char* a_tone)
        {
            return Json{ { "key", a_key }, { "title", a_title }, { "tone", a_tone },
                         { "lines", Json::array() } };
        }
    }

    Json SectionsFromPayload(const Json& a_payload, const std::string& a_presetName)
    {
        Json sections = Json::array();
        if (!a_payload.is_object() || !a_payload.value("ok", false)) {
            return sections;
        }

        auto identity = Section("identity", "Identity", "normal");
        identity["lines"].push_back(std::format("{} / {} / weight {}", Field(a_payload, "race"),
            Field(a_payload, "sex"), Field(a_payload, "weight")));
        sections.push_back(std::move(identity));

        auto heads = Section("parts", "Head parts", "normal");
        heads["parts"] = Json::array();
        for (const auto& part : Array(a_payload, "parts")) {
            const auto source     = Field(part, "source");
            const int  candidates = static_cast<int>(Array(part, "candidates").size());
            const int  chosen     = Int(part, "chosen");
            const bool hasNext    = candidates > 1;
            auto line = std::format("{}: {} ({})", Field(part, "slot"), Field(part, "editorID"),
                source == "blank" ? std::string("removed: the blank option") : source);
            if (hasNext) {
                line += std::format(" match {} of {}", chosen + 1, candidates);
            }
            heads["lines"].push_back(std::move(line));
            heads["parts"].push_back({ { "slot", Field(part, "slot") },
                                       { "editorID", Field(part, "editorID") },
                                       { "source", source },
                                       { "chosen", chosen },
                                       { "candidates", candidates },
                                       { "hasNext", hasNext } });
        }
        if (heads["parts"].empty()) {
            heads["lines"].push_back("none");
        }
        sections.push_back(std::move(heads));

        // The panel shows the first eight words and an ellipsis.
        if (const auto& words = Array(a_payload, "unmatched"); !words.empty()) {
            auto unmatched = Section("unmatched", "Not matched in your description", "warn");
            for (std::size_t i = 0; i < words.size() && i < 8; ++i) {
                unmatched["lines"].push_back(Text(words[i]));
            }
            if (words.size() > 8) {
                unmatched["lines"].push_back("...");
            }
            sections.push_back(std::move(unmatched));
        }

        if (const auto hair = a_payload.find("hairColor"); hair != a_payload.end() && hair->is_object()) {
            auto color = Section("hairColor", "Hair color", "normal");
            color["lines"].push_back(std::format("{} #{}", Field(*hair, "name"), Field(*hair, "rgb")));
            sections.push_back(std::move(color));
        }

        if (const auto& morphs = Array(a_payload, "morphs"); !morphs.empty()) {
            auto shape = Section("shape", "Shape", "normal");
            for (const auto& morph : morphs) {
                const int  index = Int(morph, "i");
                const auto axis  = (index >= 0 && index < static_cast<int>(std::size(kAxisNames)))
                                       ? std::string(kAxisNames[index])
                                       : std::format("morph[{}]", index);
                shape["lines"].push_back(std::format("{} = {}", axis, Field(morph, "v")));
            }
            sections.push_back(std::move(shape));
        }

        auto extended = Section("extended", "Extended sliders", "normal");
        for (const auto& morph : Array(a_payload, "customMorphs")) {
            const bool estimated = morph.is_object() && morph.value("estimated", false);
            const bool atLimit   = morph.is_object() && morph.value("atLimit", false);
            if (estimated || atLimit) {
                extended["lines"].push_back(std::format("{} = {} ({})", Field(morph, "slider"),
                    Field(morph, "v"),
                    estimated && atLimit ? "estimated, at limit" : estimated ? "estimated" : "at limit"));
            }
        }
        if (!extended["lines"].empty()) {
            sections.push_back(std::move(extended));
        }

        if (const auto& tints = Array(a_payload, "tints"); !tints.empty()) {
            auto section = Section("tints", "Tints", "normal");
            for (const auto& tint : tints) {
                section["lines"].push_back(std::format("{} index {}, #{}", Field(tint, "category"),
                    Field(tint, "index"), Field(tint, "argb")));
            }
            sections.push_back(std::move(section));
        }

        struct ListSection
        {
            const char* key;
            const char* title;
            const char* tone;
        };
        for (const auto& list : { ListSection{ "specWarnings", "Spec warnings", "warn" },
                 ListSection{ "notes", "Notes", "dim" },
                 ListSection{ "rnamWarnings", "Race validity", "warn" } }) {
            const auto& items = Array(a_payload, list.key);
            if (items.empty()) {
                continue;
            }
            auto section = Section(list.key, list.title, list.tone);
            for (const auto& item : items) {
                section["lines"].push_back(Text(item));
            }
            sections.push_back(std::move(section));
        }

        if (const auto& items = Array(a_payload, "unresolved"); !items.empty()) {
            auto section = Section("unresolved", "Unresolved", "bad");
            for (const auto& item : items) {
                section["lines"].push_back(
                    std::format("{}: {}", Field(item, "attribute"), Field(item, "reason")));
            }
            sections.push_back(std::move(section));
        }

        auto preset = Section("preset", "Preset", "good");
        preset["lines"].push_back(a_payload.contains("bytes")
                                      ? std::format("{} ({} bytes)", a_presetName, Field(a_payload, "bytes"))
                                      : a_presetName);
        sections.push_back(std::move(preset));
        return sections;
    }

    std::vector<PartChoice> PartChoicesFromPayload(const Json& a_payload)
    {
        std::vector<PartChoice> parts;
        for (const auto& part : Array(a_payload, "parts")) {
            PartChoice choice;
            choice.slot   = Field(part, "slot");
            choice.chosen = Int(part, "chosen");
            choice.count  = static_cast<int>(Array(part, "candidates").size());
            if (!choice.slot.empty()) {
                parts.push_back(std::move(choice));
            }
        }
        return parts;
    }

    std::string CheckSpecText(const std::string& a_text)
    {
        const auto parsed = Json::parse(a_text, nullptr, false);
        return (!parsed.is_discarded() && parsed.is_object()) ? std::string() : std::string(kWhyInvalidSpec);
    }

    NextPlan PlanNext(const std::string& a_specJson, const std::vector<PartChoice>& a_parts,
        const std::string& a_slot)
    {
        NextPlan plan;
        const auto it = std::find_if(a_parts.begin(), a_parts.end(),
            [&](const PartChoice& a_part) { return a_part.slot == a_slot; });
        if (a_slot.empty() || it == a_parts.end()) {
            plan.why = kWhyUnknownSlot;
            return plan;
        }
        if (it->count < 2) {
            plan.why = kWhyNoNext;
            return plan;
        }
        auto spec = Json::parse(a_specJson, nullptr, false);
        if (spec.is_discarded() || !spec.is_object()) {
            plan.why = kWhyInvalidSpec;
            return plan;
        }
        // The panel's Next button, as written in panel/index.html.
        if (!spec.contains("parts") || !spec["parts"].is_object()) {
            spec["parts"] = Json::object();
        }
        if (!spec["parts"].contains(a_slot) || !spec["parts"][a_slot].is_object()) {
            spec["parts"][a_slot] = Json::object();
        }
        const int chosen = it->chosen > 0 ? it->chosen : 0;
        plan.pick = (chosen + 1) % it->count;
        spec["parts"][a_slot]["pick"] = plan.pick;
        plan.specJson = spec.dump(2);
        return plan;
    }

    PanelResult PanelResultFromPayload(const std::string& a_payloadText)
    {
        PanelResult result;
        auto        payload = Json::parse(a_payloadText, nullptr, false);
        if (payload.is_discarded() || !payload.is_object()) {
            // The page reports a payload it cannot read; pass it on as it came.
            result.text = a_payloadText;
            return result;
        }
        payload["sections"] = SectionsFromPayload(payload, Field(payload, "presetPath"));
        if (payload.value("ok", false)) {
            result.parts = PartChoicesFromPayload(payload);
        }
        result.text = payload.dump();
        return result;
    }

    std::string PanelNext(const std::string& a_envelopeText, const std::vector<PartChoice>& a_parts)
    {
        const auto  envelope = Json::parse(a_envelopeText, nullptr, false);
        const auto  slot     = Field(envelope, "slot");
        const auto  plan     = PlanNext(Field(envelope, "spec"), a_parts, slot);
        const Json  answer{ { "ok", plan.why.empty() }, { "why", plan.why }, { "slot", slot },
                            { "pick", plan.pick }, { "spec", plan.specJson } };
        return answer.dump();
    }

    std::string VerifyJslotRoundTrip(const std::string& a_text)
    {
        try {
            const auto root = Jslot::Json::parse(a_text);
            const auto back = Jslot::Preset::Parse(root).Serialize();
            if (back != root) {
                return "re-serialized preset differs from the written text";
            }
            return {};
        } catch (const std::exception& e) {
            return std::format("round-trip failed: {}", e.what());
        }
    }

    std::string PresetNameFor(std::uint32_t a_id)
    {
        const auto slot = a_id == 0 ? 1u : ((a_id - 1) % kPresetRing) + 1;
        return std::format("Likeness_Lifecast_{}", slot);
    }

    // ---------------------------------------------------------- listeners

    ListenerPlan PlanListeners(bool a_lifecastLoaded)
    {
        ListenerPlan plan;
        if (a_lifecastLoaded) {
            plan.senders.emplace_back("Lifecast");
            plan.line = "[api] Lifecast is loaded - listening for its interface request";
        } else {
            plan.line = "[api] Lifecast is not installed - the Likeness panel runs standalone";
        }
        plan.senders.emplace_back("Likeness");
        return plan;
    }

    // ----------------------------------------------------------- settings

    namespace Settings
    {
        namespace
        {
            struct Entry
            {
                const char*              key;
                const char*              type;
                const char*              label;
                std::vector<const char*> options;
                Json                     def;
                long long                min{ 0 };
                long long                max{ 0 };
            };

            const std::vector<Entry>& Entries()
            {
                static const std::vector<Entry> entries = {
                    { "overlayHotkey", "text",
                        "Panel hotkey (a key name, for example Numpad2)", {}, "Numpad2" },
                    { "panel", "enum",
                        "Panel: auto = inside the host interface when there is one, standalone = always separate",
                        { "auto", "standalone" }, "auto" },
                    { "backend", "enum", "UI framework that draws the standalone panel",
                        { "auto", "prisma", "magelight" }, "auto" },
                    { "overlayRequireRaceMenu", "bool", "Open the panel only while RaceMenu is open", {}, true },
                    { "overlayPauseGame", "bool", "Pause the game while the Prisma panel is open", {}, false },
                    { "parserMode", "enum", "How a description is understood",
                        { "rules", "llm" }, "rules" },
                    { "parserEndpoint", "text", "Language model endpoint (OpenAI-compatible)", {},
                        "http://127.0.0.1:11434/v1/chat/completions" },
                    { "parserModel", "text", "Language model name", {}, "llama3.1" },
                    { "parserApiKey", "secret", "Language model API key", {}, "" },
                    { "parserAllowExternal", "bool",
                        "Allow an endpoint that is not on this computer (sends your text out)", {}, false },
                    { "parserTimeoutMs", "int", "Language model timeout in milliseconds", {}, 180000,
                        1000, 3600000 },
                };
                return entries;
            }

            const Entry* Find(const std::string& a_key)
            {
                for (const auto& entry : Entries()) {
                    if (a_key == entry.key) {
                        return &entry;
                    }
                }
                return nullptr;
            }

            // Parses a JSON file with comments; false (and a_error) on failure,
            // a missing file is not a failure.
            bool ReadFile(const std::string& a_path, Json& a_out, bool& a_exists, std::string& a_error)
            {
                std::ifstream stream(a_path, std::ios::binary);
                if (!stream) {
                    a_exists = false;
                    return true;
                }
                a_exists = true;
                const auto parsed = Json::parse(stream, nullptr, false, true);
                if (parsed.is_discarded() || !parsed.is_object()) {
                    a_error = std::format("{} is not a valid JSON object", a_path);
                    return false;
                }
                a_out = parsed;
                return true;
            }
        }

        Loaded LoadEffective(const std::string& a_configPath, const std::string& a_overlayPath)
        {
            Loaded loaded;
            Json   base = Json::object();
            Json   over = Json::object();
            bool   baseExists = false;
            bool   overExists = false;
            std::string error;
            if (!ReadFile(a_configPath, base, baseExists, error)) {
                loaded.error = error;
            }
            error.clear();
            if (!ReadFile(a_overlayPath, over, overExists, error)) {
                if (!loaded.error.empty()) {
                    loaded.error += "; ";
                }
                loaded.error += error;
            }
            loaded.anyFile = baseExists || overExists;
            loaded.root    = base;
            for (auto it = over.begin(); it != over.end(); ++it) {
                loaded.root[it.key()] = it.value();
            }
            return loaded;
        }

        Json SchemaJson()
        {
            Json array = Json::array();
            for (const auto& entry : Entries()) {
                Json item;
                item["key"]     = entry.key;
                item["type"]    = entry.type;
                item["label"]   = entry.label;
                item["options"] = Json::array();
                for (const char* option : entry.options) {
                    item["options"].push_back(option);
                }
                item["default"] = entry.def;
                // Every key loads once at game start (D016, T008b lesson).
                item["restart"] = true;
                array.push_back(std::move(item));
            }
            return array;
        }

        Json GetJson(const Json& a_effective)
        {
            Json out = Json::object();
            for (const auto& entry : Entries()) {
                const auto it = a_effective.find(entry.key);
                Json value = (it != a_effective.end()) ? *it : entry.def;
                if (std::string(entry.type) == "secret") {
                    const bool set = value.is_string() && !value.get<std::string>().empty();
                    out[entry.key] = set ? "set" : "unset";
                } else if (std::string(entry.type) == "text" && !value.is_string()) {
                    out[entry.key] = value.dump();
                } else {
                    out[entry.key] = value;
                }
            }
            return out;
        }

        std::optional<Json> Convert(const std::string& a_key, const std::string& a_value,
            std::string& a_error)
        {
            const auto* entry = Find(a_key);
            if (!entry) {
                a_error = "unknown key";
                return std::nullopt;
            }
            const std::string type = entry->type;

            if (type == "bool") {
                if (a_value == "true" || a_value == "1") {
                    return Json(true);
                }
                if (a_value == "false" || a_value == "0") {
                    return Json(false);
                }
                a_error = "expected true or false";
                return std::nullopt;
            }
            if (type == "int") {
                long long number = 0;
                const auto [ptr, ec] = std::from_chars(
                    a_value.data(), a_value.data() + a_value.size(), number);
                if (ec != std::errc() || ptr != a_value.data() + a_value.size()) {
                    a_error = "expected a whole number";
                    return std::nullopt;
                }
                if (number < entry->min || number > entry->max) {
                    a_error = std::format("expected a number from {} to {}", entry->min, entry->max);
                    return std::nullopt;
                }
                return Json(number);
            }
            if (type == "float") {
                char* end = nullptr;
                const double number = std::strtod(a_value.c_str(), &end);
                if (a_value.empty() || end != a_value.c_str() + a_value.size()) {
                    a_error = "expected a number";
                    return std::nullopt;
                }
                return Json(number);
            }
            if (type == "enum") {
                for (const char* option : entry->options) {
                    if (a_value == option) {
                        return Json(a_value);
                    }
                }
                a_error = "not one of the options";
                return std::nullopt;
            }

            // text and secret
            if (a_value.size() > 512) {
                a_error = "longer than 512 characters";
                return std::nullopt;
            }
            for (const unsigned char c : a_value) {
                if (c < 0x20 || c == 0x7F) {
                    a_error = "control characters are not allowed";
                    return std::nullopt;
                }
            }
            if (a_key == "overlayHotkey" && !KeyNames::ToScancode(a_value)) {
                a_error = "not a key name Likeness recognizes";
                return std::nullopt;
            }
            return Json(a_value);
        }

        bool Set(const std::string& a_overlayPath, const std::string& a_key,
            const std::string& a_value, std::string& a_error)
        {
            const auto converted = Convert(a_key, a_value, a_error);
            if (!converted) {
                return false;
            }

            Json        overlay = Json::object();
            bool        exists  = false;
            std::string readError;
            if (!ReadFile(a_overlayPath, overlay, exists, readError)) {
                // Unreadable overlay: do not replace what the player may have
                // edited by hand.
                a_error = readError;
                return false;
            }
            overlay[a_key] = *converted;

            std::error_code ec;
            const std::filesystem::path path(a_overlayPath);
            if (path.has_parent_path()) {
                std::filesystem::create_directories(path.parent_path(), ec);
            }
            const auto tmp = std::filesystem::path(a_overlayPath + ".tmp");
            {
                std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                if (!out) {
                    a_error = "cannot write the settings file";
                    return false;
                }
                out << overlay.dump(2, ' ', true) << "\n";
                out.flush();
                if (!out) {
                    a_error = "cannot write the settings file";
                    return false;
                }
            }
            std::filesystem::rename(tmp, path, ec);
            if (ec) {
                a_error = std::format("cannot replace the settings file: {}", ec.message());
                std::filesystem::remove(tmp, ec);
                return false;
            }
            return true;
        }
    }
}
