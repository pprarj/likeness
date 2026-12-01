#pragma once

// Pure logic behind the plugin API (api/LikenessAPI.h): the JSON response, the
// settings schema and the settings store. No engine, no CommonLib - compiled
// both into the plugin and into the offline suite (api_tests).

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::Api
{
    using Json = nlohmann::json;

    // ------------------------------------------------------------- response

    struct Response
    {
        std::uint32_t            id{ 0 };
        bool                     ok{ false };
        std::string              why;
        std::vector<std::string> summary;
        std::string              preset;
        std::vector<std::string> approx;
        long long                ms{ 0 };
        // Version 3 (K10l): the result by section, as the panel shows it.
        // Empty when ok is false.
        Json                     sections = Json::array();
    };

    // {id, ok, why, summary[], preset, approx[], ms, sections[]}, ASCII only.
    [[nodiscard]] std::string ToText(const Response& a_response);

    // ------------------------------------------------- version 3 (K10l)

    // Stable why codes added in version 3.
    inline constexpr auto kWhyInvalidSpec = "invalid-spec";
    inline constexpr auto kWhyUnknownSlot = "unknown-slot";
    inline constexpr auto kWhyNoNext      = "no-next";

    // The answer to Parse: the spec as text, as the parser wrote it.
    struct ParseResponse
    {
        std::uint32_t            id{ 0 };
        bool                     ok{ false };
        std::string              why;
        std::string              mode;
        std::string              spec;
        std::vector<std::string> notes;
        long long                ms{ 0 };
    };

    // {id, ok, why, mode, spec, notes[], ms}, ASCII only.
    [[nodiscard]] std::string ToText(const ParseResponse& a_response);

    [[nodiscard]] ParseResponse ParseFailure(std::uint32_t a_id, const std::string& a_why, long long a_ms);

    // The sections of the result, built from the applier payload in the order
    // and with the titles of the panel's result box (panel/index.html,
    // LikenessOnResult). Each is {key, title, tone, lines[]}; the head-part
    // section also has parts[] = {slot, editorID, source, chosen,
    // candidates, hasNext}.
    [[nodiscard]] Json SectionsFromPayload(const Json& a_payload, const std::string& a_presetName);

    // What Next needs to remember of one head part of an answer.
    struct PartChoice
    {
        std::string slot;
        int         chosen{ 0 };
        int         count{ 0 };  // candidates that scored
    };
    [[nodiscard]] std::vector<PartChoice> PartChoicesFromPayload(const Json& a_payload);

    // Empty when a_text is a JSON object (what GenerateFromSpec accepts);
    // otherwise kWhyInvalidSpec.
    [[nodiscard]] std::string CheckSpecText(const std::string& a_text);

    // The spec of the next candidate for a_slot: the rule of the panel's Next
    // button - parts.<slot>.pick = (chosen + 1) % count, wrapping after the
    // last. why is empty on success; otherwise kWhyUnknownSlot (no head part
    // in that slot), kWhyNoNext (fewer than two candidates) or
    // kWhyInvalidSpec (the remembered spec is not a JSON object).
    struct NextPlan
    {
        std::string why;
        std::string specJson;
        int         pick{ 0 };
    };
    [[nodiscard]] NextPlan PlanNext(const std::string& a_specJson,
        const std::vector<PartChoice>& a_parts, const std::string& a_slot);

    // ------------------------------------------------------- panel (K10m)

    // Likeness's own panel draws the same sections and asks the same Next as
    // the API (B21), so the two summaries come from one function.

    // What LikenessOnResult receives: the applier payload with "sections"
    // added, the preset shown by its presetPath as the panel always showed it.
    // parts is set only for an ok payload: a failed Generate leaves the
    // result on screen, and its Next with it.
    struct PanelResult
    {
        std::string                            text;
        std::optional<std::vector<PartChoice>> parts;
    };
    [[nodiscard]] PanelResult PanelResultFromPayload(const std::string& a_payloadText);

    // The panel's Next. a_envelopeText is {"spec": "<spec text>", "slot": "..."}
    // (the spec as it is in the editor); a_parts are the choices of the result
    // on screen. Answer: {ok, why, slot, pick, spec}, why as in PlanNext.
    [[nodiscard]] std::string PanelNext(const std::string& a_envelopeText,
        const std::vector<PartChoice>& a_parts);

    [[nodiscard]] Response Failure(std::uint32_t a_id, const std::string& a_why, long long a_ms);

    // True for a resolver note that says a stand-in was used (a race or part
    // fallback, a nearest color, a sex default, a dropped or missing slider).
    // Extended sliders carry a structured mark (estimated, atLimit) and are
    // read from the payload's customMorphs; this wording list is what is left
    // for what the resolver does not mark (D084).
    [[nodiscard]] bool IsApproxNote(const std::string& a_note);

    // Builds the response from the payload Applier::ApplySpecJsonNamed returns.
    [[nodiscard]] Response FromApplierPayload(std::uint32_t a_id, const Json& a_payload,
        const std::string& a_presetName, long long a_ms);

    // Round-trip self-test of the writer on text it just produced (contract
    // 2.3): parse, re-serialize, compare. Empty = MATCH, otherwise the reason.
    [[nodiscard]] std::string VerifyJslotRoundTrip(const std::string& a_text);

    // The preset name a request id tries first: a ring of kPresetRing
    // names. The name written can differ - the next free one when this is a
    // preset that is not from this menu session (Core/PresetLifetime, D135).
    inline constexpr std::uint32_t kPresetRing = 16;
    [[nodiscard]] std::string PresetNameFor(std::uint32_t a_id);

    // ------------------------------------------------------------ listeners

    // Who the plugin listens to for RequestPluginInterface, decided at
    // kPostLoad from whether SKSE has a plugin named "Lifecast" (D108).
    // Likeness itself is always listened to (the apiSelfTest probe); the
    // Lifecast only when it is loaded, because asking SKSE to listen to a
    // plugin it does not have fails and the CommonLib wrapper logs that as an
    // error. `line` is the one info line the load writes either way.
    struct ListenerPlan
    {
        std::vector<std::string> senders;
        std::string              line;
    };
    [[nodiscard]] ListenerPlan PlanListeners(bool a_lifecastLoaded);

    // ------------------------------------------------------------- settings

    namespace Settings
    {
        // The player-facing file, with comments (D016).
        inline constexpr auto kConfigPath  = "Data/SKSE/Plugins/Likeness.jsonc";
        // Written by SettingsSet, read AFTER the file above: its keys win.
        // Plain JSON, so writing it never costs the comments of the .jsonc.
        inline constexpr auto kOverlayPath = "Data/SKSE/Plugins/Likeness.settings.json";

        struct Loaded
        {
            bool        anyFile{ false };  // at least one of the two files exists
            std::string error;             // a file was not valid JSON (the rest still applies)
            Json        root = Json::object();
        };

        // Likeness.jsonc, then the overlay on top. Nothing throws.
        [[nodiscard]] Loaded LoadEffective(const std::string& a_configPath,
            const std::string& a_overlayPath);

        // [{key,type,label,options,default,restart}, ...]
        [[nodiscard]] Json SchemaJson();

        // key -> current value from an effective root; a secret is "set"/"unset".
        [[nodiscard]] Json GetJson(const Json& a_effective);

        // Validates a_value for a_key and returns the typed value to store.
        // On failure returns nullopt and fills a_error.
        [[nodiscard]] std::optional<Json> Convert(const std::string& a_key,
            const std::string& a_value, std::string& a_error);

        // Convert + write into the overlay file (atomic replace). False and
        // a_error on failure; the existing overlay is then left as it was.
        [[nodiscard]] bool Set(const std::string& a_overlayPath, const std::string& a_key,
            const std::string& a_value, std::string& a_error);
    }
}
