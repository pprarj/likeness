#include "Api/Api.h"

#include "Api/ApiCore.h"
#include "Core/Applier.h"
#include "Core/Overlay.h"
#include "Core/Parser.h"
#include "Core/PresetLifetime.h"
#include "Core/SpecMerge.h"
#include "Version.h"

#include "LikenessAPI.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <functional>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace Likeness::Api
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        // How many successful answers Refine and Next can build on.
        constexpr std::size_t kRememberedSpecs = 16;

        // What an answered-ok request leaves behind: its spec (Refine, Next)
        // and, per head part, the chosen candidate and how many there were
        // (Next, K10l). A few hundred bytes each, kRememberedSpecs of them,
        // for the life of the process.
        struct Remembered
        {
            std::string             spec;
            std::vector<PartChoice> parts;
        };

        struct Pending
        {
            LikenessAPI::ResultCallback callback{ nullptr };
            void*                       user{ nullptr };
            bool                        cancelled{ false };
            Clock::time_point           start{};
        };

        std::mutex                      g_mutex;
        std::map<std::uint32_t, Pending>     g_pending;
        std::map<std::uint32_t, Remembered>  g_specs;  // answered ok -> its spec and parts
        std::atomic<std::uint32_t>      g_nextId{ 0 };
        std::atomic<bool>               g_ready{ false };
        std::vector<LikenessAPI::IReadinessListener*> g_listeners;
        LikenessAPI::IHost*             g_host{ nullptr };

        // Strings handed out by Settings*: valid until the next call of the
        // same method, as the header promises.
        std::string g_schemaText;
        std::string g_getText;
        std::string g_lastError;

        long long ElapsedMs(const Pending& a_pending)
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - a_pending.start).count();
        }

        // Takes the pending entry out; nullopt when it is already gone.
        std::optional<Pending> Take(std::uint32_t a_id)
        {
            std::lock_guard lock(g_mutex);
            const auto it = g_pending.find(a_id);
            if (it == g_pending.end()) {
                return std::nullopt;
            }
            Pending pending = it->second;
            g_pending.erase(it);
            return pending;
        }

        // Delivers the answer: erases the pending entry first, then calls out
        // with no lock held (the caller's callback may start a new request).
        void Finish(std::uint32_t a_id, Response a_response)
        {
            const auto taken = Take(a_id);
            if (!taken) {
                return;
            }
            const Pending pending = *taken;
            if (pending.cancelled) {
                // Cancel() promised why="cancelled" and nothing written.
                a_response = Failure(a_id, "cancelled", 0);
            }
            a_response.id = a_id;
            a_response.ms = ElapsedMs(pending);
            const auto text = ToText(a_response);
            spdlog::info("[api] request {} answered: ok={} why='{}' preset='{}' {} ms",
                a_id, a_response.ok, a_response.why, a_response.preset, a_response.ms);
            if (pending.callback) {
                pending.callback(a_id, text.c_str(), pending.user);
            }
        }

        // The Parse answer (version 3), same rules as Finish.
        void FinishParse(std::uint32_t a_id, ParseResponse a_response)
        {
            const auto taken = Take(a_id);
            if (!taken) {
                return;
            }
            const Pending pending = *taken;
            if (pending.cancelled) {
                a_response = ParseFailure(a_id, "cancelled", 0);
            }
            a_response.id = a_id;
            a_response.ms = ElapsedMs(pending);
            const auto text = ToText(a_response);
            spdlog::info("[api] parse request {} answered: ok={} why='{}' mode='{}' spec {} bytes, "
                         "{} note(s), {} ms",
                a_id, a_response.ok, a_response.why, a_response.mode, a_response.spec.size(),
                a_response.notes.size(), a_response.ms);
            if (pending.callback) {
                pending.callback(a_id, text.c_str(), pending.user);
            }
        }

        bool IsCancelled(std::uint32_t a_id)
        {
            std::lock_guard lock(g_mutex);
            const auto it = g_pending.find(a_id);
            return it == g_pending.end() || it->second.cancelled;
        }

        void Remember(std::uint32_t a_id, const std::string& a_spec, std::vector<PartChoice> a_parts)
        {
            std::lock_guard lock(g_mutex);
            g_specs[a_id] = Remembered{ a_spec, std::move(a_parts) };
            while (g_specs.size() > kRememberedSpecs) {
                g_specs.erase(g_specs.begin());
            }
        }

        std::optional<Remembered> RememberedAnswer(std::uint32_t a_id)
        {
            std::lock_guard lock(g_mutex);
            const auto it = g_specs.find(a_id);
            if (it == g_specs.end()) {
                return std::nullopt;
            }
            return it->second;
        }

        std::optional<std::string> RememberedSpec(std::uint32_t a_id)
        {
            const auto answer = RememberedAnswer(a_id);
            if (!answer) {
                return std::nullopt;
            }
            return answer->spec;
        }

        // spec -> resolver -> .jslot, through the same pipeline the panel's
        // "Save as" uses. It resolves against the live catalog and writes the
        // file; it never reads or changes the player (D071).
        void WriteAndFinish(std::uint32_t a_id, const std::string& a_specJson)
        {
            if (IsCancelled(a_id)) {
                Finish(a_id, Failure(a_id, "cancelled", 0));
                return;
            }
            // A passage file: deleted when RaceMenu closes (D111). Written
            // under the id's ring name, or the next free one when that name
            // is a preset that is not from this menu session (D135); the
            // answer carries the name actually written.
            const auto payloadText = Core::Applier::ApplySpecJsonPassage(
                a_specJson, Core::PresetLifetime::RingCandidates(a_id));
            auto       payload     = Json::parse(payloadText, nullptr, false);
            if (payload.is_discarded()) {
                payload = Json::object();
            }
            const auto preset =
                payload.is_object() ? payload.value("preset", std::string()) : std::string();
            auto response = FromApplierPayload(a_id, payload,
                preset.empty() ? PresetNameFor(a_id) : preset, 0);

            if (response.ok) {
                // Round-trip of the writer on the file it just wrote (contract
                // 2.3, "every new use").
                std::string path = payload.value("presetPath", std::string());
                std::ifstream in(path, std::ios::binary);
                std::ostringstream text;
                text << in.rdbuf();
                const auto problem = in ? VerifyJslotRoundTrip(text.str())
                                        : std::string("cannot read back the written preset");
                if (!problem.empty()) {
                    spdlog::error("[api] request {}: {} ({})", a_id, problem, path);
                    response = Failure(a_id, "preset check failed: " + problem, 0);
                } else {
                    Remember(a_id, a_specJson, PartChoicesFromPayload(payload));
                }
            }
            Finish(a_id, std::move(response));
        }

        void OnParsed(std::uint32_t a_id, Core::Parser::Outcome a_outcome,
            const std::optional<std::string>& a_baseSpec)
        {
            if (IsCancelled(a_id)) {
                Finish(a_id, Failure(a_id, "cancelled", 0));
                return;
            }
            if (!a_outcome.ok) {
                Finish(a_id, Failure(a_id,
                    a_outcome.error.empty() ? std::string("the text could not be understood")
                                            : a_outcome.error, 0));
                return;
            }
            if (!a_baseSpec) {
                WriteAndFinish(a_id, a_outcome.specJson);
                return;
            }
            const auto base  = Json::parse(*a_baseSpec, nullptr, false);
            const auto delta = Json::parse(a_outcome.specJson, nullptr, false);
            const auto merged = SpecMerge::Merge(
                base.is_discarded() ? Json::object() : base,
                delta.is_discarded() ? Json::object() : delta);
            WriteAndFinish(a_id, merged.dump(2));
        }

        // a_parse: the request answers in the Parse shape (version 3), also
        // when it is refused here as not-ready.
        std::uint32_t Schedule(LikenessAPI::ResultCallback a_callback, void* a_user,
            std::function<void(std::uint32_t)> a_work, bool a_parse = false)
        {
            if (!a_callback) {
                return 0;
            }
            auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                spdlog::error("[api] no task interface - request refused");
                return 0;
            }
            const auto id = ++g_nextId;
            {
                std::lock_guard lock(g_mutex);
                Pending pending;
                pending.callback = a_callback;
                pending.user     = a_user;
                pending.start    = Clock::now();
                g_pending[id]    = pending;
            }
            tasks->AddTask([id, a_parse, work = std::move(a_work)]() {
                if (!g_ready.load()) {
                    if (a_parse) {
                        FinishParse(id, ParseFailure(id, "not-ready", 0));
                    } else {
                        Finish(id, Failure(id, "not-ready", 0));
                    }
                    return;
                }
                work(id);
            });
            return id;
        }

        bool Blank(const char* a_text)
        {
            if (!a_text) {
                return true;
            }
            for (const char* c = a_text; *c; ++c) {
                if (!std::isspace(static_cast<unsigned char>(*c))) {
                    return false;
                }
            }
            return true;
        }

        class Interface final : public LikenessAPI::IPluginInterface
        {
        public:
            LikenessAPI::PluginAPIVersion GetPluginAPIVersion() override
            {
                return LikenessAPI::PluginAPIVersion::v3;
            }

            const char* GetLikenessVersion() override { return Likeness::Version::kString; }

            bool IsReady() override { return g_ready.load(); }

            bool RegisterHost(LikenessAPI::IHost* a_host) override
            {
                std::lock_guard lock(g_mutex);
                g_host = a_host;
                spdlog::info("[api] host {}", a_host ? "registered" : "cleared");
                return true;
            }

            std::uint32_t Generate(const char* a_text, LikenessAPI::ResultCallback a_callback,
                void* a_user) override
            {
                const std::string text = a_text ? a_text : "";
                spdlog::info("[api] Generate ({} bytes)", text.size());
                return Schedule(a_callback, a_user, [text](std::uint32_t id) {
                    if (Blank(text.c_str())) {
                        Finish(id, Failure(id, "empty-text", 0));
                        return;
                    }
                    Core::Parser::ParseDescriptionAsync(text, [id](Core::Parser::Outcome outcome) {
                        OnParsed(id, std::move(outcome), std::nullopt);
                    });
                });
            }

            std::uint32_t Refine(std::uint32_t a_previousId, const char* a_text,
                LikenessAPI::ResultCallback a_callback, void* a_user) override
            {
                const std::string text = a_text ? a_text : "";
                spdlog::info("[api] Refine of {} ({} bytes)", a_previousId, text.size());
                return Schedule(a_callback, a_user, [a_previousId, text](std::uint32_t id) {
                    if (Blank(text.c_str())) {
                        Finish(id, Failure(id, "empty-text", 0));
                        return;
                    }
                    const auto base = RememberedSpec(a_previousId);
                    if (!base) {
                        Finish(id, Failure(id, "unknown-id", 0));
                        return;
                    }
                    Core::Parser::ParseDeltaAsync(text, *base,
                        [id, base](Core::Parser::Outcome outcome) {
                            OnParsed(id, std::move(outcome), base);
                        });
                });
            }

            std::uint32_t Random(LikenessAPI::ResultCallback a_callback, void* a_user) override
            {
                spdlog::info("[api] Random");
                return Schedule(a_callback, a_user, [](std::uint32_t id) {
                    Core::Parser::GenerateRandomSpec([id](Core::Parser::Outcome outcome) {
                        OnParsed(id, std::move(outcome), std::nullopt);
                    });
                });
            }

            bool Cancel(std::uint32_t a_id) override
            {
                std::lock_guard lock(g_mutex);
                const auto it = g_pending.find(a_id);
                if (it == g_pending.end() || it->second.cancelled) {
                    return false;
                }
                it->second.cancelled = true;
                spdlog::info("[api] request {} cancelled while pending", a_id);
                return true;
            }

            const char* SettingsSchema() override
            {
                g_schemaText = Settings::SchemaJson().dump(-1, ' ', true);
                return g_schemaText.c_str();
            }

            const char* SettingsGet() override
            {
                const auto loaded = Settings::LoadEffective(Settings::kConfigPath, Settings::kOverlayPath);
                g_getText = Settings::GetJson(loaded.root).dump(-1, ' ', true);
                return g_getText.c_str();
            }

            bool SettingsSet(const char* a_key, const char* a_value) override
            {
                const std::string key   = a_key ? a_key : "";
                const std::string value = a_value ? a_value : "";
                g_lastError.clear();
                // A secret's value never reaches the log; for the others it is
                // useful in a bug report.
                const bool secret = key == "parserApiKey";
                if (!Settings::Set(Settings::kOverlayPath, key, value, g_lastError)) {
                    spdlog::warn("[api] SettingsSet {} refused: {}", key, g_lastError);
                    return false;
                }
                spdlog::info("[api] SettingsSet {} = {} (saved in {}; takes effect on the next game start)",
                    key, secret ? std::string("(secret, not logged)") : value,
                    Settings::kOverlayPath);
                return true;
            }

            const char* SettingsLastError() override { return g_lastError.c_str(); }

            // Version 2 (K10b). Core::Overlay reads Likeness.jsonc once and
            // holds the key it uses; this reports that one, so it matches what
            // the hotkey actually does. The config has no modifiers.
            bool GetHotkey(std::uint32_t* a_scancode, std::uint32_t* a_modifiers) override
            {
                if (a_modifiers) {
                    *a_modifiers = 0;
                }
                if (!a_scancode) {
                    return false;
                }
                const auto scancode = Core::Overlay::HotkeyScancode();
                if (scancode == 0) {
                    return false;
                }
                *a_scancode = scancode;
                return true;
            }

            // Version 3 (K10l, D125): what the standalone panel offers besides
            // the v2 methods. Same paths as the panel's buttons: Parse is the
            // panel's Parse Description (Overlay.cpp OnJsParse), GenerateFromSpec
            // writes the spec through the same pipeline as Generate, Next is
            // the panel's Next button (parts.<slot>.pick, PlanNext).

            std::uint32_t Parse(const char* a_text, LikenessAPI::ResultCallback a_callback,
                void* a_user) override
            {
                const std::string text = a_text ? a_text : "";
                spdlog::info("[api] Parse ({} bytes)", text.size());
                return Schedule(a_callback, a_user, [text](std::uint32_t id) {
                    if (Blank(text.c_str())) {
                        FinishParse(id, ParseFailure(id, "empty-text", 0));
                        return;
                    }
                    Core::Parser::ParseDescriptionAsync(text, [id](Core::Parser::Outcome outcome) {
                        if (IsCancelled(id)) {
                            FinishParse(id, ParseFailure(id, "cancelled", 0));
                            return;
                        }
                        ParseResponse response;
                        response.id    = id;
                        response.ok    = outcome.ok;
                        response.mode  = outcome.mode;
                        response.notes = outcome.notes;
                        if (outcome.ok) {
                            response.spec = outcome.specJson;
                        } else {
                            response.why = outcome.error.empty()
                                               ? std::string("the text could not be understood")
                                               : outcome.error;
                        }
                        FinishParse(id, std::move(response));
                    });
                }, /*a_parse=*/true);
            }

            std::uint32_t GenerateFromSpec(const char* a_specJson,
                LikenessAPI::ResultCallback a_callback, void* a_user) override
            {
                const std::string spec = a_specJson ? a_specJson : "";
                spdlog::info("[api] GenerateFromSpec ({} bytes)", spec.size());
                return Schedule(a_callback, a_user, [spec](std::uint32_t id) {
                    if (Blank(spec.c_str())) {
                        Finish(id, Failure(id, "empty-text", 0));
                        return;
                    }
                    if (const auto why = CheckSpecText(spec); !why.empty()) {
                        Finish(id, Failure(id, why, 0));
                        return;
                    }
                    WriteAndFinish(id, spec);
                });
            }

            std::uint32_t Next(std::uint32_t a_resultId, const char* a_slot,
                LikenessAPI::ResultCallback a_callback, void* a_user) override
            {
                const std::string slot = a_slot ? a_slot : "";
                spdlog::info("[api] Next of {} in slot '{}'", a_resultId, slot);
                return Schedule(a_callback, a_user, [a_resultId, slot](std::uint32_t id) {
                    const auto answer = RememberedAnswer(a_resultId);
                    if (!answer) {
                        Finish(id, Failure(id, "unknown-id", 0));
                        return;
                    }
                    const auto plan = PlanNext(answer->spec, answer->parts, slot);
                    if (!plan.why.empty()) {
                        Finish(id, Failure(id, plan.why, 0));
                        return;
                    }
                    spdlog::info("[api] request {}: Next of {} sets parts.{}.pick = {}", id,
                        a_resultId, slot, plan.pick);
                    WriteAndFinish(id, plan.specJson);
                });
            }
        };

        Interface g_interface;

        // ---------------------------------------------------------- self-test
        // The probe the K8 round reads instead of the Lifecast: it asks for
        // the interface through the real message path and drives it like a
        // consumer, logging each raw answer. Off unless apiSelfTest is true.

        class ProbeListener final : public LikenessAPI::IReadinessListener
        {
        public:
            void LikenessIsReady() override { spdlog::info("[api-selftest] LikenessIsReady received"); }
            void LikenessIsNoLongerReady() override
            {
                spdlog::info("[api-selftest] LikenessIsNoLongerReady received");
            }
        };

        ProbeListener                 g_probeListener;
        LikenessAPI::IPluginInterface* g_probe{ nullptr };
        std::uint32_t                 g_probeFirstId{ 0 };
        // Version 3 stages (K10l): the spec Parse gave, the answer the spec
        // made, and two of its head-part slots - one with a next candidate,
        // one without.
        std::string                   g_probeSpec;
        std::uint32_t                 g_probeSpecId{ 0 };
        std::string                   g_probeNextSlot;
        std::string                   g_probeNoNextSlot;

        void ProbeStep(std::uint32_t a_stage);

        void ProbeCallback(std::uint32_t a_id, const char* a_json, void* a_user)
        {
            const auto stage = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(a_user));
            spdlog::info("[api-selftest] stage {} id {} raw answer: {}", stage, a_id,
                a_json ? a_json : "(null)");
            if (stage == 1) {
                g_probeFirstId = a_id;
            }
            const auto answer = Json::parse(a_json ? a_json : "", nullptr, false);
            if (stage == 6 && answer.is_object() && answer.value("ok", false)) {
                g_probeSpec = answer.value("spec", std::string());
            }
            if (stage == 7 && answer.is_object() && answer.value("ok", false)) {
                g_probeSpecId = a_id;
                for (const auto& section : answer.value("sections", Json::array())) {
                    if (!section.is_object() || section.value("key", std::string()) != "parts") {
                        continue;
                    }
                    for (const auto& part : section.value("parts", Json::array())) {
                        const auto slot = part.value("slot", std::string());
                        auto& target = part.value("hasNext", false) ? g_probeNextSlot : g_probeNoNextSlot;
                        if (target.empty()) {
                            target = slot;
                        }
                    }
                }
                spdlog::info("[api-selftest] answer {}: slot with a next candidate '{}', slot without '{}'",
                    a_id, g_probeNextSlot, g_probeNoNextSlot);
            }
            ProbeStep(stage + 1);
        }

        void* Stage(std::uint32_t a_stage)
        {
            return reinterpret_cast<void*>(static_cast<std::uintptr_t>(a_stage));
        }

        void ProbeStep(std::uint32_t a_stage)
        {
            switch (a_stage) {
            case 1: {
                std::uint32_t scancode = 0;
                std::uint32_t modifiers = 0xFF;
                const bool known = g_probe->GetHotkey(&scancode, &modifiers);
                spdlog::info("[api-selftest] hotkey: known {}, scancode {}, modifiers {} "
                             "(api version {})", known, scancode, modifiers,
                    static_cast<std::uint32_t>(g_probe->GetPluginAPIVersion()));
                spdlog::info("[api-selftest] schema: {}", g_probe->SettingsSchema());
                spdlog::info("[api-selftest] values (a secret must read only set/unset): {}",
                    g_probe->SettingsGet());
                // Two statements per probe, on purpose (K10c, B13 item 4): as
                // arguments of one call MSVC evaluates them right to left, so
                // SettingsLastError() returned c_str() of the string the
                // SettingsSet in the same call then overwrote - a dangling read
                // that put non-ASCII bytes in the log. The text is copied
                // before anything else can touch it.
                const bool        badRefused = !g_probe->SettingsSet("parserTimeoutMs", "abc");
                const std::string badError   = g_probe->SettingsLastError();
                spdlog::info("[api-selftest] bad value refused: {} ({})", badRefused, badError);
                const bool        unknownRefused = !g_probe->SettingsSet("noSuchKey", "1");
                const std::string unknownError   = g_probe->SettingsLastError();
                spdlog::info("[api-selftest] unknown key refused: {} ({})", unknownRefused,
                    unknownError);
                g_probe->Generate("a pale nord woman with blue eyes and blond hair",
                    &ProbeCallback, Stage(1));
                break;
            }
            case 2:
                g_probe->Refine(g_probeFirstId, "make the eyes green", &ProbeCallback, Stage(2));
                break;
            case 3:
                g_probe->Refine(99999, "make the eyes green", &ProbeCallback, Stage(3));
                break;
            case 4:
                g_probe->Random(&ProbeCallback, Stage(4));
                break;
            case 5: {
                const auto id = g_probe->Generate("a scarred orc man", &ProbeCallback, Stage(5));
                spdlog::info("[api-selftest] Cancel({}) returned {} (answer must be why=cancelled)",
                    id, g_probe->Cancel(id));
                break;
            }
            // ---- version 3 (K10l, D125)
            case 6:
                spdlog::info("[api-selftest] v3: Parse (answer: spec text and notes, nothing written)");
                g_probe->Parse("a pale nord woman with blue eyes and long braided hair", &ProbeCallback,
                    Stage(6));
                break;
            case 7:
                spdlog::info("[api-selftest] v3: GenerateFromSpec of the parsed spec ({} bytes; "
                             "answer: a preset with sections)", g_probeSpec.size());
                g_probe->GenerateFromSpec(g_probeSpec.c_str(), &ProbeCallback, Stage(7));
                break;
            case 8:
                if (g_probeSpecId == 0 || g_probeNextSlot.empty()) {
                    spdlog::info("[api-selftest] v3: Next skipped - answer {} has no slot with a next "
                                 "candidate", g_probeSpecId);
                    ProbeStep(9);
                    break;
                }
                spdlog::info("[api-selftest] v3: Next of {} in '{}' (answer: a new preset, the next "
                             "candidate chosen)", g_probeSpecId, g_probeNextSlot);
                g_probe->Next(g_probeSpecId, g_probeNextSlot.c_str(), &ProbeCallback, Stage(8));
                break;
            case 9:
                if (g_probeSpecId == 0 || g_probeNoNextSlot.empty()) {
                    spdlog::info("[api-selftest] v3: Next without a next skipped - answer {} has no "
                                 "slot with fewer than two candidates", g_probeSpecId);
                    ProbeStep(10);
                    break;
                }
                spdlog::info("[api-selftest] v3: Next of {} in '{}' (answer must be why=no-next)",
                    g_probeSpecId, g_probeNoNextSlot);
                g_probe->Next(g_probeSpecId, g_probeNoNextSlot.c_str(), &ProbeCallback, Stage(9));
                break;
            case 10:
                spdlog::info("[api-selftest] v3: Next in a slot the answer does not have (answer must "
                             "be why=unknown-slot)");
                g_probe->Next(g_probeSpecId, "no_such_slot", &ProbeCallback, Stage(10));
                break;
            case 11:
                spdlog::info("[api-selftest] v3: Next of an unknown id (answer must be why=unknown-id)");
                g_probe->Next(99999, "hair", &ProbeCallback, Stage(11));
                break;
            case 12:
                spdlog::info("[api-selftest] v3: GenerateFromSpec of text that is not JSON (answer must "
                             "be why=invalid-spec)");
                g_probe->GenerateFromSpec("{ not json", &ProbeCallback, Stage(12));
                break;
            case 13:
                spdlog::info("[api-selftest] v3: Parse of blank text (answer must be why=empty-text)");
                g_probe->Parse("   ", &ProbeCallback, Stage(13));
                break;
            default:
                spdlog::info("[api-selftest] done");
                break;
            }
        }

        void RunProbe()
        {
            const auto loaded = Settings::LoadEffective(Settings::kConfigPath, Settings::kOverlayPath);
            if (!loaded.root.value("apiSelfTest", false)) {
                return;
            }
            spdlog::info("[api-selftest] apiSelfTest is on - asking for the interface by SKSE message "
                         "to \"{}\"", LikenessAPI::kPluginName);
            LikenessAPI::SKSEMessages::RequestPluginInterface request{};
            request.version                = LikenessAPI::PluginAPIVersion::Latest;
            request.pluginInterface        = &g_probe;
            request.readinessEventListener = &g_probeListener;
            const bool dispatched = SKSE::GetMessagingInterface()->Dispatch(
                LikenessAPI::SKSEMessages::RequestPluginInterface::type, &request,
                static_cast<std::uint32_t>(sizeof(request)), LikenessAPI::kPluginName);
            spdlog::info("[api-selftest] Dispatch returned {}, interface {}", dispatched,
                g_probe ? "written" : "NOT written (the message did not reach the handler)");
            if (!g_probe) {
                // Same object, direct: the rest of the probe still measures the
                // interface even when the message path failed.
                g_probe = &g_interface;
            }
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([]() { ProbeStep(1); });
            }
        }

        void OnApiMessage(SKSE::MessagingInterface::Message* a_msg)
        {
            if (a_msg && a_msg->type == LikenessAPI::SKSEMessages::RequestPluginInterface::type) {
                HandleRequestMessage(a_msg->sender, a_msg->data, a_msg->dataLen);
            }
        }
    }

    std::uint32_t RequestMessageType()
    {
        return LikenessAPI::SKSEMessages::RequestPluginInterface::type;
    }

    namespace
    {
        const SKSE::LoadInterface* g_load{ nullptr };
    }

    void RememberLoadInterface(const SKSE::LoadInterface* a_skse)
    {
        g_load = a_skse;
    }

    void RegisterListeners()
    {
        auto* messaging = SKSE::GetMessagingInterface();
        if (!messaging) {
            spdlog::warn("[api] no messaging interface - the plugin API cannot be offered");
            return;
        }
        // SKSE's RegisterListener(name) fails exactly when GetPluginInfo(name)
        // is null: both look the name up in the same loaded-plugin table, and
        // the PluginInfo names are filled in just before kPostLoad (D108).
        // Asking first keeps the expected absence out of the CommonLib's
        // "Failed to register messaging listener" error line.
        const bool lifecast = g_load && g_load->GetPluginInfo("Lifecast") != nullptr;
        const auto plan     = PlanListeners(lifecast);
        spdlog::info("{}", plan.line);
        for (const auto& sender : plan.senders) {
            spdlog::info("[api] listener for messages from '{}': {}", sender,
                messaging->RegisterListener(sender.c_str(), OnApiMessage));
        }
    }

    void HandleRequestMessage(const char* a_sender, const void* a_data, std::uint32_t a_dataLen)
    {
        const std::string sender = a_sender ? a_sender : "(unknown)";
        if (!a_data || a_dataLen < sizeof(LikenessAPI::SKSEMessages::RequestPluginInterface)) {
            spdlog::warn("[api] request from '{}' refused: payload too short ({} bytes, need {})",
                sender, a_dataLen, sizeof(LikenessAPI::SKSEMessages::RequestPluginInterface));
            return;
        }
        // The caller owns the struct; it is only valid during this call.
        LikenessAPI::SKSEMessages::RequestPluginInterface request{};
        std::memcpy(&request, a_data, sizeof(request));

        // v1 and v2 callers keep the same object: versions 2 and 3 only
        // appended methods (and v3 a result field a v2 reader ignores).
        if (request.version != LikenessAPI::PluginAPIVersion::v1 &&
            request.version != LikenessAPI::PluginAPIVersion::v2 &&
            request.version != LikenessAPI::PluginAPIVersion::v3) {
            spdlog::warn("[api] request from '{}' refused: version {} is not supported",
                sender, static_cast<std::uint32_t>(request.version));
            return;
        }
        if (!request.pluginInterface || !request.readinessEventListener) {
            spdlog::warn("[api] request from '{}' refused: no interface slot or no listener", sender);
            return;
        }

        *request.pluginInterface = &g_interface;
        bool ready = false;
        {
            std::lock_guard lock(g_mutex);
            g_listeners.push_back(request.readinessEventListener);
            ready = g_ready.load();
        }
        spdlog::info("[api] interface handed to '{}' (version {}); ready now: {}", sender,
            static_cast<std::uint32_t>(request.version), ready);
        if (ready) {
            request.readinessEventListener->LikenessIsReady();
        }
    }

    void OnDataLoaded()
    {
        std::vector<LikenessAPI::IReadinessListener*> listeners;
        {
            std::lock_guard lock(g_mutex);
            g_ready   = true;
            listeners = g_listeners;
        }
        spdlog::info("[api] ready; telling {} listener(s)", listeners.size());
        for (auto* listener : listeners) {
            listener->LikenessIsReady();
        }
        RunProbe();
    }

    std::optional<bool> TryShowHostSection()
    {
        LikenessAPI::IHost* host = nullptr;
        {
            std::lock_guard lock(g_mutex);
            host = g_host;
        }
        if (!host) {
            return std::nullopt;
        }
        try {
            const bool shown = host->ShowSection();
            spdlog::info("[api] host ShowSection() returned {}", shown);
            return shown;
        } catch (...) {
            spdlog::error("[api] host ShowSection() threw - treating it as false");
            return false;
        }
    }
}
