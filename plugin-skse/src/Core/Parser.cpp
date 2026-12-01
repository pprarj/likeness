#include "Parser.h"

#include "Api/ApiCore.h"
#include "HairBank.h"
#include "HairLength.h"
#include "Packs.h"
#include "LiveCatalog.h"
#include "LlmCore.h"
#include "LlmTransport.h"
#include "ParserVocab.h"
#include "RandomSpec.h"
#include "RuleParser.h"

#include <chrono>
#include <format>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <thread>

#include <nlohmann/json.hpp>

namespace Likeness::Core::Parser
{
    namespace
    {
        using Json = nlohmann::json;

        // .jsonc, not .json - see Core/Overlay.cpp's kConfigPath comment
        // (D016): same file both modules read, comments need the extension
        // to stop tripping standard-JSON linters.
        constexpr auto kConfigPath = "Data/SKSE/Plugins/Likeness.jsonc";

        // Same file as the overlay config, parser's own keys. Read once per
        // game load (edit + restart, like every Likeness config - T008b
        // lesson is documented in the sample file).
        struct Config
        {
            std::string   mode{ "rules" };
            std::string   endpoint{ "http://127.0.0.1:11434/v1/chat/completions" };
            std::string   model{ "llama3.1" };
            std::string   apiKey;
            bool          allowExternal{ false };
            // 180s default: a local server's FIRST request after startup
            // (or after its idle keep-alive window - Ollama's is 5 minutes
            // by default) pays model-load time on top of generation time,
            // easily exceeding a "web API" timeout. Non-streaming requests
            // (BuildRequestBody sets stream=false) block for the whole
            // thing in one WinHttpReceiveResponse call - T009b V019 update.
            std::uint32_t timeoutMs{ 180000 };
        };

        Config         g_config;
        std::once_flag g_configOnce;

        void LoadConfigOnce()
        {
            std::call_once(g_configOnce, []() {
                // Likeness.jsonc, then Likeness.settings.json on top (what the
                // plugin API's SettingsSet writes); see Api/ApiCore.h.
                const auto loaded = Api::Settings::LoadEffective(
                    Api::Settings::kConfigPath, Api::Settings::kOverlayPath);
                if (!loaded.anyFile) {
                    spdlog::info("[parser] {} not found - defaults (mode=rules)",
                        kConfigPath);
                    return;
                }
                if (!loaded.error.empty()) {
                    spdlog::warn("[parser] {} - the readable part still applies",
                        loaded.error);
                }
                try {
                    const auto& root = loaded.root;
                    g_config.mode = root.value("parserMode", g_config.mode);
                    g_config.endpoint = root.value("parserEndpoint", g_config.endpoint);
                    g_config.model = root.value("parserModel", g_config.model);
                    g_config.apiKey = root.value("parserApiKey", g_config.apiKey);
                    g_config.allowExternal = root.value("parserAllowExternal",
                        g_config.allowExternal);
                    g_config.timeoutMs = root.value("parserTimeoutMs",
                        g_config.timeoutMs);
                    spdlog::info(
                        "[parser] config loaded: mode={}, endpoint={}, model={}, "
                        "allowExternal={}, timeoutMs={}, apiKey={}",
                        g_config.mode, g_config.endpoint, g_config.model,
                        g_config.allowExternal, g_config.timeoutMs,
                        g_config.apiKey.empty() ? "(none)" : "(set, not logged)");
                } catch (const std::exception& e) {
                    spdlog::warn("[parser] {} is not valid JSON ({}) - defaults",
                        kConfigPath, e.what());
                }
            });
        }

        // Catalog vocabulary + the hair length/style phrases the installed
        // hairs can serve: style phrases from the YPS bank (B2), length
        // phrases from the bank, the measured table or the names (K10j,
        // D115). Never a phrase nothing installed can serve.
        [[nodiscard]] ParserVocab::Vocabulary BuildVocabulary(
            const CatalogModel::Catalog& a_catalog)
        {
            auto vocab = ParserVocab::Build(a_catalog);
            const auto& bank = HairBank::RuntimeBank();
            vocab.hairBankPhrases = HairLength::ServablePhrases(
                bank.Loaded() ? &bank : nullptr, &Packs::RuntimePacks(), a_catalog);
            spdlog::info(
                "[parser] hair length/style phrases advertised to the parser: {} "
                "(YPS bank {})",
                vocab.hairBankPhrases.size(), bank.Loaded() ? "loaded" : "not installed");
            return vocab;
        }

        void Deliver(Callback& a_callback, Outcome a_outcome)
        {
            spdlog::info(
                "[parser] outcome: ok={}, mode={}, notes={}, error='{}'",
                a_outcome.ok, a_outcome.mode, a_outcome.notes.size(),
                a_outcome.error);
            for (const auto& note : a_outcome.notes) {
                spdlog::info("[parser]   note: {}", note);
            }
            // The full spec, one line. Byte counts alone made the in-game
            // round of 2026-08-09 undiagnosable from the log (impossible to
            // tell WHAT the llm returned) - log the actual JSON.
            if (a_outcome.ok) {
                const auto compact =
                    Json::parse(a_outcome.specJson, nullptr, false);
                spdlog::info("[parser] spec: {}",
                    compact.is_discarded() ? a_outcome.specJson
                                           : compact.dump());
            }
            a_callback(std::move(a_outcome));
        }

        void RunRules(const std::string& a_description,
                      const ParserVocab::Vocabulary& a_vocab,
                      Callback& a_callback)
        {
            const auto parsed = RuleParser::Parse(a_description, a_vocab);
            Outcome outcome;
            outcome.ok = true;
            outcome.mode = "rules";
            outcome.specJson = parsed.spec.dump(2);
            outcome.notes = parsed.notes;
            Deliver(a_callback, std::move(outcome));
        }

        // When a_baseSpecJson is set this is a DELTA parse: the request is
        // built with the current spec as context, and the validated result
        // passes through the identity sanitizer before delivery.
        void RunLlm(const std::string& a_text,
                    const ParserVocab::Vocabulary& a_vocab,
                    Callback a_callback,
                    std::optional<std::string> a_baseSpecJson = std::nullopt)
        {
            const auto gate = LlmCore::GateEndpoint(
                g_config.endpoint, g_config.allowExternal);
            spdlog::info("[parser] endpoint gate: allowed={} - {}",
                gate.allowed, gate.reason);
            if (!gate.allowed) {
                Outcome outcome;
                outcome.mode = "llm";
                outcome.error = gate.reason;
                Deliver(a_callback, std::move(outcome));
                return;
            }

            const bool isDelta = a_baseSpecJson.has_value();
            const auto body = (isDelta
                ? LlmCore::BuildDeltaRequestBody(
                      g_config.model, a_text, *a_baseSpecJson, a_vocab)
                : LlmCore::BuildRequestBody(
                      g_config.model, a_text, a_vocab)).dump();
            spdlog::info("[parser] llm request{}: {} bytes to {} (model {})",
                isDelta ? " (delta)" : "", body.size(), g_config.endpoint,
                g_config.model);

            // Blocking HTTP on a detached worker; result marshaled back to
            // the main thread through the SKSE task queue.
            std::thread([body, isDelta, text = a_text, vocab = a_vocab,
                         callback = std::move(a_callback)]() mutable {
                auto response = LlmTransport::PostJson(
                    g_config.endpoint, body, g_config.apiKey,
                    g_config.timeoutMs);
                SKSE::GetTaskInterface()->AddTask(
                    [response = std::move(response), isDelta,
                     text = std::move(text), vocab = std::move(vocab),
                     callback = std::move(callback)]() mutable {
                        Outcome outcome;
                        outcome.mode = "llm";
                        if (!response.ok) {
                            outcome.error = std::format(
                                "transport: {} (status {})",
                                response.error, response.status);
                            Deliver(callback, std::move(outcome));
                            return;
                        }
                        auto validated =
                            LlmCore::ValidateCompletion(response.body);
                        if (!validated.ok) {
                            outcome.error = validated.error;
                            Deliver(callback, std::move(outcome));
                            return;
                        }
                        Json spec = validated.spec;
                        spec = LlmCore::NormalizePartsKeywords(
                            spec, validated.warnings);
                        if (isDelta) {
                            spec = LlmCore::SanitizeDeltaFragment(
                                spec, text, validated.warnings);
                        } else {
                            // Sex, race and weight only from words in the
                            // text; what it leaves out is the character's
                            // (Core/KeepCurrent, D094/D095).
                            spec = LlmCore::SanitizeIdentity(
                                spec, text, "identity sanitizer", validated.warnings);
                        }
                        // T011: llama3.1 turned "big mouth" into lipstick
                        // (delta) and into an invalid parts.lips slot
                        // (full parse) - both times with no shape at all.
                        // The rule parser reads the same text
                        // deterministically; categories it derives that
                        // the llm missed are adopted. Runs on BOTH paths:
                        // rodada 3 showed the full-parse path losing
                        // "big mouth" silently while the delta path was
                        // already protected.
                        const auto rules = RuleParser::Parse(text, vocab);
                        spec = LlmCore::AdoptMissingCategories(
                            spec, rules.spec, validated.warnings);
                        // K10b: the removal sign and the "not matched" words
                        // come from the same rules reading, in both parsers.
                        spec = LlmCore::ReconcileRemovals(
                            spec, rules.spec, text, validated.warnings);
                        spec = LlmCore::ReconcileUnmatched(spec, rules.spec);
                        outcome.ok = true;
                        outcome.specJson = spec.dump(2);
                        outcome.notes = std::move(validated.warnings);
                        outcome.notes.push_back(
                            "llm parser: review the spec before generating - "
                            "the model chooses blind, you are the eyes");
                        Deliver(callback, std::move(outcome));
                    });
            }).detach();
        }
    }

    void ParseDescriptionAsync(const std::string& a_description, Callback a_callback)
    {
        LoadConfigOnce();

        if (a_description.find_first_not_of(" \t\r\n") == std::string::npos) {
            Outcome outcome;
            outcome.mode = Mode();
            outcome.error = "description is empty";
            Deliver(a_callback, std::move(outcome));
            return;
        }

        // Catalog + vocabulary on the main thread (TESDataHandler); both
        // backends receive the same context (SPEC: catalog as context).
        const auto catalog = LiveCatalog::Build();
        const auto vocab = BuildVocabulary(catalog);

        if (g_config.mode == "llm") {
            RunLlm(a_description, vocab, std::move(a_callback));
        } else {
            if (g_config.mode != "rules") {
                spdlog::warn(
                    "[parser] unknown parserMode '{}' - using rules",
                    g_config.mode);
            }
            RunRules(a_description, vocab, a_callback);
        }
    }

    void ParseDeltaAsync(const std::string& a_adjustment,
                         const std::string& a_baseSpecJson,
                         Callback a_callback)
    {
        LoadConfigOnce();

        if (a_adjustment.find_first_not_of(" \t\r\n") == std::string::npos) {
            Outcome outcome;
            outcome.mode = Mode();
            outcome.error = "adjustment is empty";
            Deliver(a_callback, std::move(outcome));
            return;
        }

        const auto catalog = LiveCatalog::Build();
        const auto vocab = BuildVocabulary(catalog);

        if (g_config.mode == "llm") {
            RunLlm(a_adjustment, vocab, std::move(a_callback), a_baseSpecJson);
        } else {
            // The rule parser is already fragment-safe: it only emits keys
            // whose words appear in the text, so the adjustment alone is
            // the whole input.
            RunRules(a_adjustment, vocab, a_callback);
        }
    }

    void GenerateRandomSpec(Callback a_callback)
    {
        // Real entropy lives here (runtime-only), never in Core/RandomSpec
        // itself - the pure module takes a seed so it stays unit-testable
        // and deterministic, same pure/runtime split as every other engine-
        // adjacent wrapper in this project (e.g. LlmTransport around
        // LlmCore).
        std::random_device                      entropy;
        const auto                              clockBits = static_cast<std::uint64_t>(
            std::chrono::high_resolution_clock::now().time_since_epoch().count());
        const std::uint64_t seed =
            clockBits ^ (static_cast<std::uint64_t>(entropy()) << 32) ^ entropy();

        const auto catalog = LiveCatalog::Build();

        // Lock identity to the actor currently in RaceMenu (D039): a .jslot
        // preset carries no race/sex of its own - RaceMenu applies whatever
        // head part formIDs the resolved spec lists, blind to whether they
        // were flagged for the actor's actual sex. Randomizing identity.sex/
        // race freely could hand the player a preset that visibly breaks
        // their character. RE::Actor::GetRace() (Actor.h:587) is the live,
        // authoritative race (not the base-record TESNPC::originalRace,
        // which would not track a race that changed after the base record
        // was set); TESActorBaseData::IsFemale() (TESActorBaseData.h:103,
        // inherited by TESNPC) is the ACBS sex flag - both confirmed by
        // commonlib-scout against the vendored header.
        RandomSpec::Constraints constraints;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            if (auto* npc = player->GetActorBase()) {
                constraints.forceFemale = npc->IsFemale();
            }
            if (auto* race = player->GetRace()) {
                constraints.forceRaceFormIdentifier = LiveCatalog::FormIdentifierOf(race);
            }
        }
        spdlog::info(
            "[parser] random spec identity lock: sex={}, race={}",
            constraints.forceFemale
                ? (*constraints.forceFemale ? "female" : "male")
                : "(not locked - no player actor)",
            constraints.forceRaceFormIdentifier
                ? *constraints.forceRaceFormIdentifier
                : "(not locked - no player race)");

        const auto generated = RandomSpec::Generate(catalog, seed, constraints);

        Outcome outcome;
        outcome.ok = true;
        outcome.mode = "random";
        outcome.specJson = generated.spec.dump(2);
        outcome.notes = generated.notes;
        spdlog::info("[parser] random spec generated (seed={})", seed);
        Deliver(a_callback, std::move(outcome));
    }

    std::string Mode()
    {
        LoadConfigOnce();
        return g_config.mode == "llm" ? "llm" : "rules";
    }
}
