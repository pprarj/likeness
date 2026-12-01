#include "Overlay.h"

#include "Api/Api.h"
#include "Api/ApiCore.h"
#include "Applier.h"
#include "CancelableDelay.h"
#include "HotkeyGate.h"
#include "KeyNames.h"
#include "Parser.h"
#include "SpecMerge.h"
#include "Version.h"

#include "Panel/Backend.h"
#include "Panel/FocusWatch.h"
#include "Panel/MenuState.h"
#include "Panel/RaceMenuShield.h"

#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::Core::Overlay
{
    namespace
    {
        using Json = nlohmann::json;

        // .jsonc (not .json): the file has explanatory comments (nlohmann
        // parses with ignore_comments=true either way), and standard JSON
        // does not allow comments - a plain ".json" extension makes every
        // editor/linter flag them as syntax errors even though the loader
        // accepts them fine. ".jsonc" is a recognized extension (VS Code
        // and others switch parser mode automatically) - same content,
        // no more false positives. D016.
        constexpr auto kConfigPath = "Data/SKSE/Plugins/Likeness.jsonc";

        // Defaults when Likeness.jsonc is absent. 0x50 = DirectInput Numpad 2
        // (next to the Fase 5 applier hotkey on Numpad 1). ASSUMPTION: not
        // confirmed against real bind conflicts - same standing caveat as
        // every other hotkey (V013); configurable precisely for that reason.
        // The config spelling is the key NAME ("overlayHotkey": "Numpad2");
        // this field holds the resolved scancode.
        struct Config
        {
            std::uint32_t hotkeyScancode{ 0x50 };
            bool          pauseGame{ false };
            bool          disableFocusMenu{ false };
            bool          requireRaceMenu{ true };
            // T008 follow-up (V018): the framework's public Unfocus() closes
            // the native FocusMenu unconditionally and no focus stack exists
            // (read from PrismaUI-SKSE/framework ViewManager.cpp) - with a
            // third-party Prisma view underneath (Racemenu - Prisma UI) that
            // strands its cursor. This flag lets the T008b matrix try closing
            // WITHOUT Unfocus (Hide only).
            bool          unfocusOnClose{ true };
            // "auto", "prisma" or "magelight" (Panel/Panel.cpp).
            std::string   backend{ "auto" };
            // "auto" (the host's interface when one is registered through the
            // plugin API, else the standalone panel) or "standalone".
            std::string   panel{ "auto" };
        };

        // The framework that draws the panel, chosen at kDataLoaded
        // (Panel/Panel.cpp). Null until then and when none can.
        Panel::Backend*   g_backend{ nullptr };
        std::atomic<bool> g_open{ false };

        // When the panel last closed. The page closes on the hotkey itself
        // (it has the keyboard while open); should the same press also reach
        // the input sink, Toggle must not reopen what was just closed.
        std::chrono::steady_clock::time_point g_closedAt{};
        constexpr std::chrono::milliseconds kReopenGuard{ 250 };

        // When the panel opens and closes on the hotkey (D104). Game thread.
        HotkeyGate g_gate;
        // What the sink last saw of the hotkey, for the "[hotkey]" probe lines.
        const char*                        g_lastSeen{ "none" };
        std::chrono::steady_clock::time_point g_lastSeenAt{};
        // How long after a close the probe reads the key once more.
        constexpr std::chrono::milliseconds kProbeAfterClose{ 400 };

        // Does the panel still have the focus, on a framework that does not say
        // when it loses it (Prisma). Game thread.
        Panel::FocusWatch g_watch;

        Config            g_config;
        std::once_flag    g_configOnce;

        Panel::FocusOptions FocusOptions()
        {
            return { g_config.pauseGame, g_config.disableFocusMenu,
                     g_config.unfocusOnClose };
        }

        // Shown in the overlay's status line ("Numpad 2 toggles") and in the
        // log. Used to know four numpad codes and rendered everything else
        // as "scancode 0x44", which told a player nothing about which key
        // they had actually bound - the reason Core/KeyNames exists.
        std::string HotkeyName(std::uint32_t a_scancode)
        {
            auto name = KeyNames::ToName(a_scancode);
            if (name.empty()) {
                // Still reachable: the config accepts a raw number, and the
                // table deliberately omits a few keys with unreliable
                // scancodes (see Core/KeyNames.cpp).
                name = std::format("scancode 0x{:X}", a_scancode);
            }
            return name;
        }

        // B14 probe: one line with the engine's own state of the hotkey, read
        // from the keyboard device (curState bit 0x80 of the DirectInput
        // scancode, BSWin32KeyboardDevice.h:25) next to what the sink saw. If
        // the engine says "up" and the sink never saw an up, the key was
        // released and the queue just did not carry it.
        void LogHotkeyState(const char* a_moment)
        {
            const auto  scancode = g_config.hotkeyScancode;
            const char* engine   = "unknown (no keyboard device)";
            if (auto* manager = RE::BSInputDeviceManager::GetSingleton()) {
                if (auto* keyboard = manager->GetKeyboard()) {
                    // The field itself (BSWin32KeyboardDevice.h:34 curState,
                    // :40 GetRuntimeData), not IsPressed(): IsPressed lives
                    // in a CommonLib .cpp whose object drags in the device's
                    // unresolved virtuals at link time.
                    const auto& state = keyboard->GetRuntimeData().curState;
                    engine = scancode < sizeof(state) && (state[scancode] & 0x80) ? "DOWN" : "up";
                }
            }
            const long long sinceMs = g_lastSeenAt.time_since_epoch().count() == 0 ? -1LL :
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - g_lastSeenAt).count();
            spdlog::info("[hotkey] {}: engine key state {} (scancode 0x{:X}, {}), the sink last "
                         "saw a key {} ({} ms ago), backend {}",
                a_moment, engine, scancode, HotkeyName(scancode), g_lastSeen, sinceMs,
                g_backend ? g_backend->Name() : "none");
        }

        // Resolves the overlay hotkey out of the parsed config.
        //
        // "overlayHotkey" is the current spelling and takes a key NAME -
        // "Numpad2", "F10", "Home"; the accepted list lives in
        // Core/KeyNames.h and is reproduced in the shipped .jsonc. It also
        // still accepts a raw number, for anyone who prefers one.
        //
        // "overlayHotkeyScancode" is the 1.0/1.1 spelling: a bare decimal
        // DirectInput scancode. Still read, so a config file written against
        // the older shipped default keeps working with no edit. Only
        // consulted when "overlayHotkey" is absent.
        //
        // A name that resolves to nothing is a WARNING that keeps the
        // default, never a silent bind to 0. The overlay's only entry point
        // is this key - a dead hotkey with no explanation in the log is the
        // worst possible failure mode here, and is exactly what a typo would
        // otherwise produce.
        void LoadHotkey(const Json& a_root)
        {
            if (const auto field = a_root.find("overlayHotkey");
                field != a_root.end()) {
                if (field->is_string()) {
                    const auto text = field->get<std::string>();
                    if (const auto code = KeyNames::ToScancode(text)) {
                        g_config.hotkeyScancode = *code;
                    } else {
                        spdlog::warn(
                            "[overlay] overlayHotkey \"{}\" is not a key name "
                            "I recognize - keeping the default \"{}\". The "
                            "accepted names are listed in the comment above "
                            "that setting in {}.",
                            text,
                            KeyNames::ToConfigName(g_config.hotkeyScancode),
                            kConfigPath);
                    }
                    return;
                }
                if (field->is_number_unsigned()) {
                    g_config.hotkeyScancode = field->get<std::uint32_t>();
                    return;
                }
                spdlog::warn(
                    "[overlay] overlayHotkey must be a key name in quotes "
                    "(for example \"Numpad2\") or a scancode number - "
                    "keeping the default \"{}\".",
                    KeyNames::ToConfigName(g_config.hotkeyScancode));
                return;
            }

            const auto legacy = a_root.find("overlayHotkeyScancode");
            if (legacy == a_root.end() || !legacy->is_number_unsigned()) {
                return;
            }
            g_config.hotkeyScancode = legacy->get<std::uint32_t>();
            const auto suggestion =
                KeyNames::ToConfigName(g_config.hotkeyScancode);
            spdlog::info(
                "[overlay] read the legacy overlayHotkeyScancode field ({}) - "
                "still supported, but \"overlayHotkey\": \"{}\" is the current "
                "spelling and means the same key.",
                g_config.hotkeyScancode,
                suggestion.empty() ? std::string("<name unknown>") : suggestion);
        }

        // "backend": which UI framework draws the panel. Anything that is not
        // one of the three names keeps "auto" and says so - the panel is never
        // left without a framework over a typo.
        void LoadBackendSetting(const Json& a_root)
        {
            const auto field = a_root.find("backend");
            if (field == a_root.end()) {
                return;
            }
            const auto text = field->is_string() ? field->get<std::string>()
                                                 : std::string();
            if (text == "auto" || text == "prisma" || text == "magelight") {
                g_config.backend = text;
                return;
            }
            spdlog::warn(
                "[overlay] backend must be \"auto\", \"prisma\" or "
                "\"magelight\" - keeping \"{}\".",
                g_config.backend);
        }

        // "panel": same rule as "backend" - a typo keeps the default and says so.
        void LoadPanelSetting(const Json& a_root)
        {
            const auto field = a_root.find("panel");
            if (field == a_root.end()) {
                return;
            }
            const auto text = field->is_string() ? field->get<std::string>()
                                                 : std::string();
            if (text == "auto" || text == "standalone") {
                g_config.panel = text;
                return;
            }
            spdlog::warn(
                "[overlay] panel must be \"auto\" or \"standalone\" - keeping \"{}\".",
                g_config.panel);
        }

        void LoadConfigOnce()
        {
            std::call_once(g_configOnce, []() {
                // Likeness.jsonc, then Likeness.settings.json on top (what the
                // plugin API's SettingsSet writes); see Api/ApiCore.h.
                const auto loaded = Api::Settings::LoadEffective(
                    Api::Settings::kConfigPath, Api::Settings::kOverlayPath);
                if (!loaded.error.empty()) {
                    spdlog::warn("[overlay] {} - the readable part still applies",
                        loaded.error);
                }
                if (!loaded.anyFile) {
                    spdlog::info(
                        "[overlay] {} not found - using defaults (hotkey {} / "
                        "scancode 0x{:X}, pauseGame={}, disableFocusMenu={}, "
                        "requireRaceMenu={})",
                        kConfigPath, HotkeyName(g_config.hotkeyScancode),
                        g_config.hotkeyScancode, g_config.pauseGame,
                        g_config.disableFocusMenu, g_config.requireRaceMenu);
                    return;
                }
                try {
                    const auto& root = loaded.root;
                    LoadHotkey(root);
                    g_config.pauseGame = root.value("overlayPauseGame",
                        g_config.pauseGame);
                    g_config.disableFocusMenu = root.value("overlayDisableFocusMenu",
                        g_config.disableFocusMenu);
                    g_config.requireRaceMenu = root.value("overlayRequireRaceMenu",
                        g_config.requireRaceMenu);
                    g_config.unfocusOnClose = root.value("overlayUnfocusOnClose",
                        g_config.unfocusOnClose);
                    LoadBackendSetting(root);
                    LoadPanelSetting(root);
                    spdlog::info(
                        "[overlay] config loaded: hotkey {} (scancode 0x{:X}), "
                        "pauseGame={}, disableFocusMenu={}, requireRaceMenu={}, "
                        "unfocusOnClose={}, panel={}",
                        HotkeyName(g_config.hotkeyScancode),
                        g_config.hotkeyScancode, g_config.pauseGame,
                        g_config.disableFocusMenu, g_config.requireRaceMenu,
                        g_config.unfocusOnClose, g_config.panel);
                } catch (const std::exception& e) {
                    spdlog::warn(
                        "[overlay] {} is not valid JSON ({}) - using defaults",
                        kConfigPath, e.what());
                }
            });
        }

        // Built-in sample spec, sent to the view when Likeness_Spec.json does
        // not exist yet. Mirrors the shipped sample (the attribute spec).
        constexpr auto kSampleSpec =
            "{\n"
            "  \"spec\": 1,\n"
            "  \"identity\": { \"race\": \"nord\", \"sex\": \"female\", \"weight\": 40 },\n"
            "  \"parts\": {\n"
            "    \"eyes\": { \"keywords\": [\"blue\"] }\n"
            "  },\n"
            "  \"colors\": { \"hair\": \"blond\", \"skin\": \"fair\" }\n"
            "}\n";

        void SendOpenPayload()
        {
            if (!g_backend || !g_backend->PageReady()) {
                return;
            }
            Json payload;
            payload["version"]    = Likeness::Version::kString;
            payload["hotkeyName"] = HotkeyName(g_config.hotkeyScancode);
            // The page closes on these the way it closes on Escape (D096).
            const auto keys = KeyNames::ToBrowserKeys(g_config.hotkeyScancode);
            payload["hotkeyKeyCodes"]       = keys.keyCodes;
            payload["hotkeyNumpadKeyCodes"] = keys.numpadKeyCodes;
            payload["parserMode"] = Parser::Mode();
            if (const auto specText = Applier::ReadSpecFileText()) {
                payload["specJson"]   = *specText;
                payload["specSource"] = "file";
            } else {
                payload["specJson"]   = kSampleSpec;
                payload["specSource"] = "template";
            }
            const auto text = payload.dump();
            spdlog::info("[overlay] C++ -> JS LikenessOnOpen ({} bytes)", text.size());
            g_backend->Call("LikenessOnOpen", text.c_str());
        }

        // The head-part choices of the last ok result sent to the page: what
        // the page's Next asks about (B21). Game thread only.
        std::vector<Api::PartChoice> g_panelParts;

        // Every result goes to the page with the API's "sections" (B21).
        // Game thread.
        void SendResult(const std::string& a_payload, const char* a_what)
        {
            if (!g_backend || !g_backend->Exists()) {
                return;
            }
            auto result = Api::PanelResultFromPayload(a_payload);
            if (result.parts) {
                g_panelParts = std::move(*result.parts);
            }
            spdlog::info("[overlay] C++ -> JS LikenessOnResult ({}{} bytes)", a_what,
                result.text.size());
            g_backend->Call("LikenessOnResult", result.text.c_str());
        }

        // ------------------------------------------------ JS -> C++ listeners
        // These arrive on PrismaUI's (Ultralight) thread, not the game's main
        // thread - anything that touches game state goes through the SKSE
        // task queue (pattern read from the Add Item Menu bridge, which wraps
        // form lookups and AddObjectToContainer the same way; AddTask takes a
        // std::function<void()> - SKSE/Interfaces.h:180-195).

        void OnJsApply(const char* a_arg)
        {
            const std::string specJson = a_arg ? a_arg : "";
            spdlog::info("[overlay] JS -> C++ LikenessApply ({} bytes)", specJson.size());
            // The character's extended sliders are read first (asynchronous,
            // see Core/ActorSliders); the result comes back on the game thread.
            g_backend->RunOnGame([specJson]() {
                Applier::ApplySpecJsonAsync(specJson, [](std::string a_payload) {
                    SendResult(a_payload, "");
                });
            });
        }

        // Next on a head part of the result on screen (B21): the spec in the
        // editor with parts.<slot>.pick moved on, by the API's PlanNext. The
        // page puts it in the editor and generates as for any edit. Envelope:
        // {"spec": "<spec json>", "slot": "<slot>"}.
        void OnJsNext(const char* a_arg)
        {
            const std::string envelopeText = a_arg ? a_arg : "";
            spdlog::info("[overlay] JS -> C++ LikenessNext ({} bytes)", envelopeText.size());
            g_backend->RunOnGame([envelopeText]() {
                if (!g_backend || !g_backend->Exists()) {
                    return;
                }
                const auto text = Api::PanelNext(envelopeText, g_panelParts);
                spdlog::info("[overlay] C++ -> JS LikenessOnNext ({} bytes)", text.size());
                g_backend->Call("LikenessOnNext", text.c_str());
            });
        }

        // Fase 7: free-text description -> spec via the parser facade. The
        // result fills the spec editor in the view (human in the loop: the
        // author reviews the spec, then presses Generate).
        void OnJsParse(const char* a_arg)
        {
            const std::string description = a_arg ? a_arg : "";
            spdlog::info("[overlay] JS -> C++ LikenessParse ({} bytes)",
                description.size());
            g_backend->RunOnGame([description]() {
                Parser::ParseDescriptionAsync(description,
                    [](Parser::Outcome a_outcome) {
                        if (!g_backend || !g_backend->Exists()) {
                            return;
                        }
                        Json payload;
                        payload["ok"]    = a_outcome.ok;
                        payload["mode"]  = a_outcome.mode;
                        payload["spec"]  = a_outcome.specJson;
                        payload["notes"] = a_outcome.notes;
                        payload["error"] = a_outcome.error;
                        const auto text = payload.dump();
                        spdlog::info(
                            "[overlay] C++ -> JS LikenessOnParsed ({} bytes)",
                            text.size());
                        g_backend->Call("LikenessOnParsed",
                            text.c_str());
                    });
            });
        }

        // Fase 8: short adjustment phrase -> spec FRAGMENT (same parser as
        // Describe) -> MERGED onto the caller's current spec (SpecMerge,
        // the attribute spec 5). Delivered through the same
        // LikenessOnParsed shape as OnJsParse - the view does not need to
        // know Delta from Describe, both just fill the spec editor. Mode is
        // tagged "<backend>-delta" so the status line/log show which path
        // ran. Envelope: {"delta": "<text>", "baseSpec": "<spec json>"}.
        void OnJsDelta(const char* a_arg)
        {
            const std::string envelopeText = a_arg ? a_arg : "";
            spdlog::info("[overlay] JS -> C++ LikenessDelta ({} bytes)",
                envelopeText.size());
            g_backend->RunOnGame([envelopeText]() {
                const auto envelope = Json::parse(envelopeText, nullptr, false);
                const std::string deltaText =
                    envelope.is_discarded() ? "" : envelope.value("delta", "");
                const std::string baseSpecText =
                    envelope.is_discarded() ? "{}" : envelope.value("baseSpec", "{}");

                Parser::ParseDeltaAsync(deltaText, baseSpecText,
                    [baseSpecText](Parser::Outcome a_outcome) {
                        if (!g_backend || !g_backend->Exists()) {
                            return;
                        }
                        Json payload;
                        payload["mode"]  = a_outcome.mode + "-delta";
                        payload["notes"] = a_outcome.notes;
                        if (a_outcome.ok) {
                            const auto base =
                                Json::parse(baseSpecText, nullptr, false);
                            const auto deltaSpec =
                                Json::parse(a_outcome.specJson, nullptr, false);
                            const auto merged = SpecMerge::Merge(
                                base.is_discarded() ? Json::object() : base,
                                deltaSpec.is_discarded() ? Json::object() : deltaSpec);
                            spdlog::info("[overlay] delta merged spec: {}",
                                merged.dump());
                            payload["ok"]    = true;
                            payload["spec"]  = merged.dump(2);
                            payload["error"] = "";
                        } else {
                            payload["ok"]    = false;
                            payload["spec"]  = "";
                            payload["error"] = a_outcome.error;
                        }
                        const auto text = payload.dump();
                        spdlog::info(
                            "[overlay] C++ -> JS LikenessOnParsed (delta, {} bytes)",
                            text.size());
                        g_backend->Call("LikenessOnParsed",
                            text.c_str());
                    });
            });
        }

        // "Random preset" (Nexus feedback, 2026-08-11): no text argument at
        // all - delivered through the exact same LikenessOnParsed shape as
        // OnJsParse/OnJsDelta (mode "random" instead of "rules"/"llm"), so
        // the view's existing human-in-the-loop handling (fill the spec
        // editor, let the author review before Generate) needs no changes.
        void OnJsRandom(const char*)
        {
            spdlog::info("[overlay] JS -> C++ LikenessRandom");
            g_backend->RunOnGame([]() {
                Parser::GenerateRandomSpec([](Parser::Outcome a_outcome) {
                    if (!g_backend || !g_backend->Exists()) {
                        return;
                    }
                    Json payload;
                    payload["ok"]    = a_outcome.ok;
                    payload["mode"]  = a_outcome.mode;
                    payload["spec"]  = a_outcome.specJson;
                    payload["notes"] = a_outcome.notes;
                    payload["error"] = a_outcome.error;
                    const auto text = payload.dump();
                    spdlog::info(
                        "[overlay] C++ -> JS LikenessOnParsed (random, {} bytes)",
                        text.size());
                    g_backend->Call("LikenessOnParsed", text.c_str());
                });
            });
        }

        // Fase 8: save the CURRENT spec as a permanently named preset (does
        // not overwrite Likeness_Resolved.jslot, so it survives the next
        // Generate). Delivered through the same LikenessOnResult shape as
        // OnJsApply. Envelope: {"spec": "<spec json>", "name": "<name>",
        // "overwrite": bool}. Without overwrite=true an existing name is not
        // written: the answer is stage "exists" and the page asks (D111).
        void OnJsSaveAs(const char* a_arg)
        {
            const std::string envelopeText = a_arg ? a_arg : "";
            spdlog::info("[overlay] JS -> C++ LikenessSaveAs ({} bytes)",
                envelopeText.size());
            g_backend->RunOnGame([envelopeText]() {
                const auto envelope = Json::parse(envelopeText, nullptr, false);
                const std::string specText =
                    envelope.is_discarded() ? "" : envelope.value("spec", "");
                const std::string name =
                    envelope.is_discarded() ? "" : envelope.value("name", "");
                const bool overwrite =
                    !envelope.is_discarded() && envelope.value("overwrite", false);
                Applier::ApplySpecJsonNamedAsync(specText, name, overwrite, [](std::string a_payload) {
                    SendResult(a_payload, "save-as, ");
                });
            });
        }

        void OnJsClose(const char* a_arg)
        {
            // The page says what closed it: "button", "escape" or "hotkey".
            const std::string how = a_arg && *a_arg ? a_arg : "button";
            spdlog::info("[overlay] JS -> C++ LikenessClose ({})", how);
            // On the game thread: the listener is called on the framework's
            // thread, and Close() talks to the framework's focus state.
            g_backend->RunOnGame([]() { Close(); });
        }

        void OnJsLog(const char* a_arg)
        {
            // The view forwards window.onerror here - the log is the only
            // offline diagnostic for the page (render is in-game-only, T008).
            spdlog::warn("[overlay] view: {}", a_arg ? a_arg : "");
        }

        // Issues the focus command through the backend (Prisma: Focus() with
        // its input-routing log; Magelight: RequestUIMode). Called from the open
        // path when the document is already loaded, and from OnDomReady when the
        // first open had to defer it - see the note in OnDomReady for why
        // deferring is required. The stale-focus race (D055) is handled where
        // the read is, in Panel/PrismaBackend.cpp.
        void FocusViewAndLog(const char* a_when)
        {
            if (!g_backend || !g_backend->Exists()) {
                return;
            }
            g_backend->Focus(FocusOptions(), a_when);
            // On the game thread: Prisma calls OnDomReady on its own.
            g_backend->RunOnGame([]() {
                if (!g_open.load()) {
                    return;
                }
                if (g_backend->HeldFocus().has_value()) {
                    g_watch.Begin(Panel::FocusWatch::Clock::now());
                }
            });
            Panel::LogMenuStateSettled("panel open, focus settled");
        }

        void OnDomReady()
        {
            spdlog::info("[overlay] DOM ready");
            // First open races DOM readiness (CreateView is lazy on the same
            // hotkey press) - deliver the payload the open couldn't.
            if (g_open.load()) {
                SendOpenPayload();
                // ROOT CAUSE of T011 / the "cannot type" reports, measured
                // 2026-09-07 (the verification log, the research notes).
                //
                // The SAME race also swallows Prisma's keyboard input capture,
                // and that half had no fix. Prisma's Focus() injects a
                // focus-tracking script into the view; the injection is
                // silently dropped when the document has not finished loading.
                // That is exactly the state of the FIRST open, because
                // CreateView is lazy on the same hotkey press. Without the
                // script Prisma never learns a text field is focused, and it
                // gates every WM_CHAR while leaving WM_KEYDOWN alone - so the
                // DOM still receives keydown but never keypress or input, and
                // the caret blinks in a field that refuses text.
                //
                // Log evidence: 39 keydown, ZERO keypress, ZERO input, with
                // docFocus=true and activeElement=describe throughout. The
                // next open reused the live view (domReady already true) and
                // typed normally on the first keystroke.
                //
                // So the open path defers Focus() when the document is not
                // ready, and issues it here instead - one Focus call either
                // way, always against a loaded document.
                FocusViewAndLog("deferred to DOM ready - first-open race");
            }
        }

        // The framework took the keyboard away while the overlay wanted it
        // (Magelight: UI mode left; Prisma: the watch in OnInputPoll). Game
        // thread.
        void OnFocusLost()
        {
            spdlog::info("[overlay] the framework took the keyboard away - closing the overlay");
            Close();
        }

        // Page-to-DLL entries. Called on the framework's own thread: the
        // handlers above copy the argument and hand the game-state work to
        // Backend::RunOnGame.
        constexpr std::array<Panel::Listener, 8> kListeners{ {
            { "LikenessApply",  &OnJsApply },
            { "LikenessNext",   &OnJsNext },
            { "LikenessParse",  &OnJsParse },
            { "LikenessRandom", &OnJsRandom },
            { "LikenessDelta",  &OnJsDelta },
            { "LikenessSaveAs", &OnJsSaveAs },
            { "LikenessClose",  &OnJsClose },
            { "LikenessLog",    &OnJsLog },
        } };

        bool EnsureViewCreated()
        {
            if (!g_backend) {
                return false;
            }
            if (g_backend->Exists()) {
                return true;
            }
            return g_backend->Create(kListeners.data(), kListeners.size(),
                { &OnDomReady, &OnFocusLost });
        }

        void Open()
        {
            if (!g_backend) {
                spdlog::info(
                    "[overlay] hotkey ignored - no UI framework drives the "
                    "panel (see the [panel] backend line above).");
                return;
            }

            if (g_config.requireRaceMenu &&
                !RE::UI::GetSingleton()->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
                spdlog::info(
                    "[overlay] hotkey ignored - RaceSexMenu is not open "
                    "(overlayRequireRaceMenu=true). Open RaceMenu first "
                    "(console: showracemenu).");
                return;
            }

            if (!EnsureViewCreated()) {
                return;
            }

            // V018: with another Prisma view holding focus, closing ours leaves
            // that view's cursor stranded and no public call hands focus back
            // (header 1.5.1 has no query for which view; D085). The line makes
            // the exposure countable in the log; Magelight avoids it (D085).
            if (std::string_view(g_backend->Name()) == "prisma" &&
                g_backend->AnyFocusActive()) {
                spdlog::warn(
                    "[overlay] V018 exposure: another Prisma view holds focus "
                    "while this panel opens on Prisma. Closing it will strand "
                    "that view's cursor (toggle the hotkey or F4 twice). "
                    "backend=magelight avoids it when its page is installed.");
            }
            // The menu under the panel would keep reacting to the mouse on a
            // framework that lets it through; the shield is raised when the
            // panel is seen to have the focus (OnInputPoll), never before, so
            // a panel that cannot take the mouse leaves RaceMenu its own.
            if (g_backend->MouseReachesMenus()) {
                Panel::RaceMenuShield::Install();
            }
            g_backend->Present();
            g_open = true;
            // Focus() is what installs Prisma's keyboard input capture, and
            // that installation is dropped in silence if the document has not
            // loaded yet - the first-open race described in OnDomReady, and
            // the root cause of the "cannot type" bug. Defer it in that case;
            // OnDomReady issues it as soon as the document is ready.
            if (g_backend->PageReady()) {
                // Deferred by one task turn on purpose: a close immediately
                // before this one leaves an ASYNCHRONOUS Unfocus in flight
                // (V018), and Focus() returns early on the stale HasFocus it
                // would otherwise read - never reinstalling input capture.
                // That is the second race, and the reason a toggle sometimes
                // needs more than one press. See D055.
                SKSE::GetTaskInterface()->AddTask([]() {
                    if (g_open.load()) {
                        FocusViewAndLog("open, after task turn");
                    }
                });
            } else {
                spdlog::info(
                    "[overlay] opened with focus DEFERRED - document not "
                    "ready yet (first open creates the view lazily on this "
                    "same hotkey press). Focus will be issued on DOM ready "
                    "so Prisma's input capture lands on a loaded document.");
            }
            SendOpenPayload();
            LogHotkeyState("panel opened");
        }

        // Closes the overlay when RaceSexMenu closes underneath it - the
        // overlay only makes sense over chargen (SPEC Fase 6). Sink API
        // confirmed: MenuOpenCloseEvent.h:7-16 (menuName/opening), UI.h:54-59
        // (UI derives BSTEventSource<MenuOpenCloseEvent>), UI.h:152-156
        // (AddEventSink forwards to GetEventSource).
        class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
        public:
            static MenuSink* GetSingleton()
            {
                static MenuSink singleton;
                return &singleton;
            }

            RE::BSEventNotifyControl ProcessEvent(
                const RE::MenuOpenCloseEvent* a_event,
                RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                // Log the OPENING too, purely as a timestamp. The author
                // raised the hypothesis that opening the panel too soon after
                // entering RaceMenu is what breaks text input; there was no
                // way to measure it, because this sink only ever logged the
                // close. With this line the log carries the interval between
                // RaceSexMenu opening and the overlay opening, and the
                // hypothesis becomes a number instead of a guess. Also prints
                // whether another Prisma view already holds focus - the first
                // open of the 2026-09-07 capture had HasAnyActiveFocus=true
                // and failed, the second had false and worked (single sample,
                // see D056).
                if (a_event && a_event->opening &&
                    a_event->menuName == RE::RaceSexMenu::MENU_NAME) {
                    spdlog::info(
                        "[overlay] RaceSexMenu OPENED (timestamp for the "
                        "'opened the panel too soon' hypothesis - compare "
                        "with the next 'opened' line). HasAnyActiveFocus={}",
                        g_backend ? g_backend->AnyFocusActive() : false);
                }
                if (a_event && !a_event->opening && IsOpen() &&
                    a_event->menuName == RE::RaceSexMenu::MENU_NAME) {
                    spdlog::info("[overlay] RaceSexMenu closed - closing overlay");
                    Close();
                }
                // The presets Likeness wrote on its own in this menu session
                // go with it, open panel or not (D111).
                if (a_event && !a_event->opening &&
                    a_event->menuName == RE::RaceSexMenu::MENU_NAME) {
                    Applier::DeletePassagePresets();
                }
                return RE::BSEventNotifyControl::kContinue;
            }

        private:
            MenuSink() = default;
        };
    }

    bool InitializeApi()
    {
        LoadConfigOnce();
        Panel::PrismaStart();
        return Panel::PrismaBackend().Available();
    }

    void StartMagelight()
    {
        LoadConfigOnce();
        Panel::MagelightStart("kInputLoaded");
    }

    void ChooseBackend()
    {
        LoadConfigOnce();
        g_backend = Panel::ChooseBackend(g_config.backend);
    }

    void InstallMenuSink()
    {
        RE::UI::GetSingleton()->AddEventSink<RE::MenuOpenCloseEvent>(
            MenuSink::GetSingleton());
        spdlog::info("[overlay] MenuOpenCloseEvent sink installed");
    }

    void Toggle()
    {
        if (IsOpen()) {
            Close();
            return;
        }
        // With a host registered through the plugin API and panel = auto, the
        // hotkey asks the host for its Likeness section; the standalone panel
        // never opens over it. A host that answers false (its editor is
        // closed) or no host at all falls through to the standalone panel.
        if (const auto since = std::chrono::steady_clock::now() - g_closedAt;
            since < kReopenGuard) {
            spdlog::info("[overlay] hotkey ignored - the panel closed {} ms ago "
                         "(same key press)",
                std::chrono::duration_cast<std::chrono::milliseconds>(since).count());
            return;
        }
        LoadConfigOnce();
        if (g_config.panel == "auto") {
            if (g_config.requireRaceMenu &&
                !RE::UI::GetSingleton()->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
                spdlog::info(
                    "[overlay] hotkey ignored - RaceSexMenu is not open "
                    "(overlayRequireRaceMenu=true).");
                return;
            }
            if (const auto shown = Api::TryShowHostSection(); shown.has_value()) {
                if (*shown) {
                    return;
                }
                spdlog::info(
                    "[overlay] the host could not show its section - opening "
                    "the standalone panel");
            }
        }
        Open();
    }

    void OnHotkeyDown()
    {
        const auto now = std::chrono::steady_clock::now();
        g_lastSeen   = "down";
        g_lastSeenAt = now;
        const auto decision = g_gate.OnDown(IsOpen(), now);
        spdlog::info("[hotkey] sink saw key DOWN: {}", decision.why);
        if (decision.action == HotkeyGate::Action::kToggle) {
            Toggle();
        }
    }

    void OnHotkeyUp()
    {
        const auto now = std::chrono::steady_clock::now();
        g_lastSeen   = "up";
        g_lastSeenAt = now;
        const auto decision = g_gate.OnUp(IsOpen(), now);
        spdlog::info("[hotkey] sink saw key UP: {}", decision.why);
        if (decision.action == HotkeyGate::Action::kToggle) {
            Toggle();
        }
    }

    void OnInputPoll()
    {
        if (!g_open.load() || !g_backend) {
            return;
        }
        const auto now = Panel::FocusWatch::Clock::now();
        if (!g_watch.Due(now)) {
            return;
        }
        const auto held = g_backend->HeldFocus();
        if (!held.has_value()) {
            g_watch.Stop();
            return;
        }
        switch (g_watch.OnRead(*held, now)) {
        case Panel::FocusWatch::Event::kGained:
            spdlog::info("[overlay] the panel has the focus");
            if (g_backend->MouseReachesMenus()) {
                Panel::RaceMenuShield::Raise("the panel has the focus");
            }
            break;
        case Panel::FocusWatch::Event::kLost:
            spdlog::info("[overlay] the panel lost the focus while open ({})",
                g_backend->AnyFocusActive() ? "another view has it" : "nobody has it");
            OnFocusLost();
            break;
        case Panel::FocusWatch::Event::kNever:
            spdlog::warn("[overlay] the focus was asked for and never arrived - the panel "
                         "has no cursor; close it and open it again");
            break;
        case Panel::FocusWatch::Event::kNone:
            break;
        }
    }

    void Close()
    {
        const bool wasOpen = g_open.exchange(false);
        g_closedAt = std::chrono::steady_clock::now();
        if (wasOpen) {
            Panel::LogMenuState("panel closing");
            Panel::LogMenuStateSettled("panel closed, focus settled");
        }
        g_watch.Stop();
        Panel::RaceMenuShield::Lower("the panel closed");
        if (wasOpen) {
            // B14 probe: the key as the engine holds it as the panel closes, and
            // again a few hundred ms later (a key the page swallowed stays
            // DOWN in that second read). The second read hops to the game
            // thread; the deadline is not kept, nothing cancels it.
            LogHotkeyState("panel closing");
            CancelableDelay::Start(kProbeAfterClose, []() {
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([]() { LogHotkeyState("400 ms after close"); });
                }
            });
        }
        if (!g_backend || !g_backend->Exists()) {
            return;
        }
        // The focus diagnostics around the teardown (V018, T008) are logged by
        // the backend, next to the calls they read.
        g_backend->Dismiss(FocusOptions());
    }

    bool IsOpen()
    {
        return g_backend && g_backend->Exists() && g_open.load();
    }

    std::uint32_t HotkeyScancode()
    {
        LoadConfigOnce();
        return g_config.hotkeyScancode;
    }

    std::string ConfiguredHotkeyName()
    {
        LoadConfigOnce();
        return HotkeyName(g_config.hotkeyScancode);
    }
}
