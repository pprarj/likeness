// MagelightBackend.cpp
// Likeness
//
// The overlay on Magelight UI (API v4): one fullscreen view of
// Data/Magelight/Likeness/views/index.html, in the Panel layer, created hidden.
//
// Structure and the focus handling are the Lifecast's MagelightBackend.cpp
// (same author, GPL-3.0), cut to what Likeness needs: no exit chord (the
// Likeness panel closes by its own Close button or by Escape, and Magelight
// delivers no game key while the panel holds UI mode), no bridge protocol (the
// page calls named listeners, as on Prisma). Calls checked against the v1.9.0
// header in extern/MagelightUI (D064).
//
//  - Focus is Magelight's UI mode. RequestUIMode only queues the entry; the
//    UIModeEntered event confirms it.
//  - Escape: by default Magelight leaves UI mode on Escape. The panel sets
//    SetEscapeCapture at DOM ready, so Escape reaches the page as a key and
//    closes what the page has open; the page's Close button leaves the mode.
//  - Page listeners run on Magelight's render thread, inside the frame. The
//    argument is valid for the call only; the handlers copy it and hand the
//    game-state work to RunOnGame, which is PostGameTask - never SKSE's own
//    task queue from there (Magelight's threading contract).
//  - Events (DOM ready, UI mode entered and left) are delivered on the game
//    thread (CallbackThread::GameThread).
//  - Whether the argument of a listener arrives as raw text or as a quoted
//    string is for the page (K4) to settle; the handlers read it as text.

#include "Panel/Backend.h"
#include "Panel/SettledRead.h"

#include "MagelightUI/MagelightUI_API.h"
#include "Version.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <vector>

namespace Likeness::Panel
{
	namespace
	{
		namespace ML = MAGELIGHT_API;

		constexpr auto kModId = "Likeness";
		constexpr auto kViewName = "panel";

		// Relative to the game folder; MO2 serves it from the mod's own
		// Magelight\Likeness\views\. Magelight takes an absolute path or one
		// relative to its own runtime folder, so the absolute one is built
		// from the game's executable.
		constexpr auto kPanelFile = "Data\\Magelight\\Likeness\\views\\index.html";

		// RequestUIMode with the reclaim flag, CancelUIModeRequest (1.1.0),
		// PostGameTask (0.30.1) and SetEscapeCapture (0.28.0) are all older
		// than this. 1.5.0 is the host the same calls were measured on in the
		// Lifecast; an older host falls back to Prisma.
		constexpr std::uint32_t kMinHost = ML::PackVersion(1, 5, 0);

		const ML::MagelightApi4* g_api = nullptr;
		ML::ModId                g_mod = 0;
		ML::ViewId               g_view = 0;
		std::string              g_html;
		bool                     g_dead = false;
		Events                   g_events{};

		// The listener table the page's calls land on. Filled once, at Create,
		// and never resized after: the host holds pointers into it.
		std::vector<Listener> g_listeners;

		// Game thread writes these from events; read from any thread.
		std::atomic_bool g_domReady = false;
		std::atomic_bool g_own = false;
		std::atomic_bool g_wantFocus = false;

		// A RequestUIMode returned Ok and its UIModeEntered has not come yet.
		bool g_requested = false;

		const char* LastError()
		{
			if (!g_api || !g_mod || !g_api->GetLastErrorMessage) {
				return "";
			}
			const char* e = g_api->GetLastErrorMessage(g_mod);
			return e ? e : "";
		}

		bool OwnsMode()
		{
			return g_api && g_mod && g_api->GetUIModeOwner() == g_mod;
		}

		const char* EventName(ML::Event a_type)
		{
			switch (a_type) {
			case ML::Event::ViewDomReady:   return "ViewDomReady";
			case ML::Event::ViewLoadFailed: return "ViewLoadFailed";
			case ML::Event::ViewReloaded:   return "ViewReloaded";
			case ML::Event::ViewDestroyed:  return "ViewDestroyed";
			case ML::Event::UIModeEntered:  return "UIModeEntered";
			case ML::Event::UIModeExited:   return "UIModeExited";
			case ML::Event::FocusDenied:    return "FocusDenied";
			case ML::Event::DisplayResized: return "DisplayResized";
			case ML::Event::ConsoleMessage: return "ConsoleMessage";
			case ML::Event::RenderDead:     return "RenderDead";
			case ML::Event::HostShutdown:   return "HostShutdown";
			case ML::Event::UIModeRefused:  return "UIModeRefused";
			default:                        return "?";
			}
		}

		// Game thread.
		void IssueFocus(const char* a_when)
		{
			if (!g_api || !g_view || !g_wantFocus) {
				return;
			}
			// Reclaim: a release of ours that has not run yet is withdrawn
			// instead of exiting the mode right after this entry.
			const auto r = g_api->RequestUIMode(g_view, ML::kUIModeFlagReclaim);
			g_requested = r == ML::Result::Ok;
			spdlog::info("[magelight] focus ({}): RequestUIMode -> {}{}{}", a_when, static_cast<int>(r),
				r == ML::Result::Ok ? "" : " - ", r == ML::Result::Ok ? "" : LastError());
		}

		// Game thread.
		void GiveFocusBack(const char* a_why)
		{
			if (!g_api || !g_mod) {
				return;
			}
			if (g_requested && !g_own) {
				// The entry has not run yet: withdraw it before any release, as
				// the header asks.
				const auto c = g_api->CancelUIModeRequest(g_mod);
				spdlog::info("[magelight] focus released ({}): the entry had not run - CancelUIModeRequest -> {}", a_why,
					static_cast<int>(c));
			}
			g_requested = false;
			if (OwnsMode()) {
				const auto r = g_api->ReleaseUIMode(g_mod);
				spdlog::info("[magelight] focus released ({}): ReleaseUIMode -> {}", a_why, static_cast<int>(r));
			}
		}

		void OnDomReadyGameThread()
		{
			g_domReady = true;
			spdlog::info("[magelight] DOM ready");
			// Escape belongs to the page while it holds the mode: it closes what
			// the page has open, and the panel keeps the keyboard.
			const auto e = g_api->SetEscapeCapture(g_view, true);
			spdlog::info("[magelight] SetEscapeCapture(on) -> {}", static_cast<int>(e));
			if (g_events.onDomReady) {
				g_events.onDomReady();
			}
		}

		// Game thread (CallbackThread::GameThread).
		void OnEvent(const ML::EventData* a_ev, void*)
		{
			if (!a_ev) {
				return;
			}
			const bool ours = g_view != 0 && a_ev->view == g_view;
			const char* detail = a_ev->detail ? a_ev->detail : "";
			switch (a_ev->type) {
			case ML::Event::ViewDomReady:
				if (ours) {
					OnDomReadyGameThread();
				}
				return;
			case ML::Event::ViewLoadFailed:
				if (ours) {
					spdlog::error("[magelight] the page did not load: {}", detail);
				}
				return;
			case ML::Event::UIModeEntered:
				if (ours) {
					g_own = true;
					g_requested = false;
					spdlog::info("[magelight] UI mode entered{}{}", *detail ? " - " : "", detail);
				}
				return;
			case ML::Event::UIModeExited:
				if (ours || g_own) {
					const bool wanted = g_wantFocus;
					g_own = false;
					g_requested = false;
					g_wantFocus = false;
					spdlog::info("[magelight] UI mode left{}{}{}", *detail ? " - " : "", detail,
						wanted ? " (the panel still wanted it: the overlay closes)" : "");
					if (wanted && g_events.onFocusLost) {
						g_events.onFocusLost();
					}
				}
				return;
			case ML::Event::UIModeRefused:
				if (ours) {
					g_requested = false;
					spdlog::warn("[magelight] UI mode refused: {}", detail);
				}
				return;
			case ML::Event::FocusDenied:
				spdlog::info("[magelight] another mod asked for UI mode while the panel holds it: {}", detail);
				return;
			case ML::Event::RenderDead:
				g_dead = true;
				spdlog::error("[magelight] the overlay disabled itself for this session - no panel");
				return;
			case ML::Event::ConsoleMessage:
				if (ours && a_ev->x == 2) {
					spdlog::warn("[magelight] page error (line {}): {}", a_ev->y, detail);
				}
				return;
			default:
				if (ours) {
					spdlog::info("[magelight] event {} ({}, {}) {}", EventName(a_ev->type), a_ev->x, a_ev->y, detail);
				}
				return;
			}
		}

		void OnHostLog(int a_level, const char* a_message, void*)
		{
			const char* m = a_message ? a_message : "";
			if (a_level >= 1) {
				spdlog::warn("[magelight] host: {}", m);
			} else {
				spdlog::info("[magelight] host: {}", m);
			}
		}

		// Render thread. user is the Listener the page's call was registered
		// for; its fn copies the argument and posts the rest to the game thread.
		void OnPageCall(ML::ViewId, const char* a_arg, void* a_user)
		{
			const auto* listener = static_cast<const Listener*>(a_user);
			if (listener && listener->fn) {
				listener->fn(a_arg);
			}
		}

		// Game thread, from PostGameTask.
		void RunTask(void* a_user)
		{
			std::unique_ptr<std::function<void()>> task(static_cast<std::function<void()>*>(a_user));
			(*task)();
		}

		class MagelightPanel final : public Backend
		{
		public:
			const char* Name() const override { return "magelight"; }
			const char* Framework() const override { return "Magelight UI"; }
			const char* PanelFile() const override { return kPanelFile; }

			bool Available() override { return g_api && g_mod && !g_dead; }

			void StandDown() override
			{
				if (g_api && g_mod) {
					g_api->UnregisterMod(g_mod);
					spdlog::info("[magelight] another backend draws the panel - mod \"{}\" unregistered", kModId);
				}
				g_mod = 0;
			}

			bool Create(const Listener* a_listeners, std::size_t a_count, const Events& a_events) override
			{
				if (g_view) {
					return true;
				}
				if (!Available()) {
					spdlog::error("[magelight] Magelight UI is not registered - no panel");
					return false;
				}
				g_events = a_events;
				g_listeners.assign(a_listeners, a_listeners + a_count);

				ML::ViewDesc d{};
				d.size = sizeof(ML::ViewDesc);
				d.name = kViewName;
				d.htmlPath = g_html.c_str();
				d.anchor = ML::Anchor::TopLeft;
				d.fullscreen = true;
				d.clickThrough = false;
				d.startVisible = false;
				d.layer = ML::Layer::Panel;
				d.uiScale = 0.0f;
				d.onDomReady = nullptr;  // the ViewDomReady event, on the game thread, carries the same

				g_domReady = false;
				ML::ViewId view = 0;
				const auto r = g_api->CreateViewEx(g_mod, &d, &view);
				spdlog::info("[magelight] CreateViewEx(\"{}\") -> {} view {}{}{}", g_html, static_cast<int>(r), view,
					r == ML::Result::Ok ? "" : " - ", r == ML::Result::Ok ? "" : LastError());
				if (r != ML::Result::Ok || !view) {
					spdlog::error("[magelight] the view was refused - no panel");
					return false;
				}
				g_view = view;
				for (const auto& l : g_listeners) {
					const auto s = g_api->RegisterJSListenerEx(g_view, l.name, &OnPageCall, const_cast<Listener*>(&l));
					spdlog::info("[magelight] listener {} -> {}", l.name, static_cast<int>(s));
				}
				spdlog::info("[magelight] view {} created, {} listeners registered", g_view, g_listeners.size());
				return true;
			}

			bool Exists() const override { return g_api && g_mod && g_view && !g_dead; }

			bool PageReady() override { return Exists() && g_domReady; }

			void Present() override
			{
				spdlog::info("[magelight] focus state before open: UIModeActive={}, owner mod {} (ours {})",
					g_api->IsUIModeActive(), g_api->GetUIModeOwner(), g_mod);
				g_api->ShowView(g_view, true);
			}

			void Focus(const FocusOptions&, const char* a_when) override
			{
				if (!Exists()) {
					return;
				}
				// pauseGame and disableFocusMenu are Prisma's Focus() arguments;
				// Magelight has no counterpart (UI mode has its own flags and
				// the panel asks for none but reclaim).
				g_wantFocus = true;
				IssueFocus(a_when);
			}

			void Dismiss(const FocusOptions&) override
			{
				if (!Exists()) {
					return;
				}
				spdlog::info("[magelight] focus state before close: own {}, owner mod {} (ours {}), wantFocus {}, requested {}",
					g_own.load(), g_api->GetUIModeOwner(), g_mod, g_wantFocus.load(), g_requested);
				g_wantFocus = false;
				GiveFocusBack("closed");
				g_api->ShowView(g_view, false);
				spdlog::info("[magelight] closed (view hidden, kept alive)");
				LogSettled("task after close");
			}

			bool AnyFocusActive() override { return g_api && g_api->IsUIModeActive(); }

			void LogSettled(const char* a_what) override
			{
				// Same reason as the Prisma backend: AddTask from inside a task
				// runs in the same drain; see Panel/SettledRead.h.
				StartSettledRead(
					[](std::function<void()> a_fn) {
						if (const auto* tasks = SKSE::GetTaskInterface()) {
							tasks->AddTask(std::move(a_fn));
						}
					},
					[a_what](int a_drains) {
						if (g_api && g_view) {
							spdlog::info("[magelight] settled state ({}): own {}, owner mod {} (ours {}), UIModeActive {}, wantFocus {}, drains={}",
								a_what, g_own.load(), g_api->GetUIModeOwner(), g_mod, g_api->IsUIModeActive(), g_wantFocus.load(), a_drains);
						}
					}).detach();
			}

			// Callable from any thread (the header's threading contract).
			void Call(const char* a_function, const char* a_arg) override
			{
				if (Exists()) {
					g_api->InteropCall(g_view, a_function, a_arg);
				}
			}

			void RunOnGame(std::function<void()> a_task) override
			{
				auto* task = new std::function<void()>(std::move(a_task));
				if (g_api->PostGameTask(&RunTask, task) != ML::Result::Ok) {
					delete task;
					spdlog::warn("[magelight] a task could not be passed to the game thread - dropped");
				}
			}
		};
	}

	Backend& MagelightBackend()
	{
		static MagelightPanel s_backend;
		return s_backend;
	}

	void MagelightStart(const char* a_moment)
	{
		if (g_mod) {
			return;
		}
		static bool s_askedApi = false;
		if (!s_askedApi) {
			s_askedApi = true;
			g_api = ML::RequestApi4();
			if (!g_api) {
				spdlog::info("[magelight] Magelight UI is not loaded or did not answer (API v4 = null)");
				return;
			}
			spdlog::info("[magelight] API v4 = {}, host \"{}\" ({})", static_cast<const void*>(g_api),
				g_api->hostVersion ? g_api->hostVersion : "?", g_api->hostVersionNumber);
		}
		if (!g_api) {
			return;
		}
		if (g_api->hostVersionNumber < kMinHost) {
			static bool s_saidOld = false;
			if (!s_saidOld) {
				s_saidOld = true;
				spdlog::warn("[magelight] host {} is older than {} - not used", g_api->hostVersionNumber, kMinHost);
			}
			return;
		}

		ML::ModDesc d{};
		d.size = sizeof(ML::ModDesc);
		d.modId = kModId;
		d.displayName = "Likeness";
		d.modVersion = ML::PackVersion(Likeness::Version::kMajor, Likeness::Version::kMinor, Likeness::Version::kPatch);
		d.minHostVersion = kMinHost;
		d.callbackThread = ML::CallbackThread::GameThread;
		d.onEvent = &OnEvent;
		d.onLog = &OnHostLog;
		d.user = nullptr;
		d.sessionName = nullptr;

		ML::ModId id = 0;
		const auto r = g_api->RegisterMod(&d, &id);
		if (r != ML::Result::Ok || !id) {
			spdlog::warn("[magelight] RegisterMod(\"{}\") at {} -> {}", kModId, a_moment, static_cast<int>(r));
			return;
		}
		g_mod = id;

		wchar_t exe[MAX_PATH] = {};
		::GetModuleFileNameW(nullptr, exe, MAX_PATH);
		const auto path = std::filesystem::path(exe).parent_path() / kPanelFile;
		const auto u8 = path.u8string();
		g_html.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
		spdlog::info("[magelight] RegisterMod(\"{}\") at {} -> mod {}; page {}", kModId, a_moment, g_mod, g_html);
	}
}
