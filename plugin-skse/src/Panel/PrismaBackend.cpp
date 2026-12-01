// PrismaBackend.cpp
// Likeness
//
// The overlay on Prisma UI. Everything here used to be inside Core/Overlay.cpp
// and is moved, not rewritten: the log lines keep their text (tag "[overlay]")
// so a Likeness.log from before and after the move reads the same. The reasons
// behind the focus handling are in the comments below; the numbered findings
// (T011, V018, D055, D056) are explained where they apply.

#include "Panel/Backend.h"
#include "Panel/SettledRead.h"

// The header calls GetModuleHandle with a wide string, which only compiles
// with UNICODE defined; this project builds without it. The header is a
// third-party file and stays unedited (extern/prismaui-api/ORIGEM.md), so the
// name is mapped here, for this one include (D069).
#undef GetModuleHandle
#define GetModuleHandle GetModuleHandleW
#include "prismaui-api/PrismaUI_API.h"
#undef GetModuleHandle

#include <atomic>

namespace Likeness::Panel
{
	namespace
	{
		// Path is relative to Data/PrismaUI/views (deploy convention
		// confirmed against the installed "Racemenu - Prisma UI" mod, which
		// ships PrismaUI/views/RaceMenuPrisma/index.html).
		constexpr auto kViewHtmlPath = "Likeness/index.html";

		PRISMA_UI_API::IVPrismaUI1* g_api{ nullptr };
		PrismaView                  g_view{ 0 };
		std::atomic<bool>           g_domReady{ false };
		Events                      g_events{};

		void OnDomReady(PrismaView)
		{
			g_domReady = true;
			if (g_events.onDomReady) {
				g_events.onDomReady();
			}
		}

		class PrismaPanel final : public Backend
		{
		public:
			const char* Name() const override { return "prisma"; }
			const char* Framework() const override { return "Prisma UI"; }
			const char* PanelFile() const override { return "Data\\PrismaUI\\views\\Likeness\\index.html"; }

			bool Available() override { return g_api != nullptr; }

			bool Create(const Listener* a_listeners, std::size_t a_count, const Events& a_events) override
			{
				if (g_view) {
					return true;
				}
				if (!g_api) {
					return false;
				}
				g_events = a_events;
				spdlog::info("[overlay] creating view (lazy, first open): {}", kViewHtmlPath);
				g_view = g_api->CreateView(kViewHtmlPath, &OnDomReady);
				if (!g_view) {
					spdlog::error("[overlay] CreateView failed for {}", kViewHtmlPath);
					return false;
				}
				g_api->Hide(g_view);
				for (std::size_t i = 0; i < a_count; ++i) {
					g_api->RegisterJSListener(g_view, a_listeners[i].name, a_listeners[i].fn);
				}
				spdlog::info("[overlay] view {} created, listeners registered", g_view);
				return true;
			}

			bool Exists() const override { return g_api && g_view; }

			bool PageReady() override { return Exists() && g_domReady.load(); }

			void Present() override
			{
				spdlog::info(
					"[overlay] focus state before open: HasAnyActiveFocus={}",
					g_api->HasAnyActiveFocus());
				g_api->Show(g_view);
			}

			// Issues the Prisma focus command and logs the input-routing fields.
			// Called from the open path when the document is already loaded, and
			// from the DOM-ready event when the first open had to defer it - see
			// the note in Overlay.cpp for why deferring is required.
			void Focus(const FocusOptions& a_options, const char* a_when) override
			{
				if (!Exists()) {
					return;
				}
				// SECOND RACE, distinct from the DOM-ready one (D055).
				//
				// Prisma's Focus() returns EARLY, doing nothing, when the view
				// already reports focus - and an early return means the keyboard
				// input capture is never (re)installed, which is the same mute
				// field as the first-open race. Meanwhile Unfocus() is
				// ASYNCHRONOUS: this project already measured it (V018), and the
				// close path logs HasFocus=true in-frame and false only one task
				// queue turn later. So reopening the panel before that settles
				// hands Focus() a stale true and the toggle silently does nothing.
				//
				// That is why the toggle sometimes needs several presses. Callers
				// issue this from a task turn so a pending Unfocus has drained,
				// but the read below still guards the case, and names it in the
				// log instead of leaving another invisible failure.
				const bool staleFocus = g_api->HasFocus(g_view);
				if (staleFocus) {
					spdlog::warn(
						"[overlay] Focus() about to run with HasFocus already "
						"true ({}). Prisma returns early in that case and does "
						"NOT reinstall keyboard input capture - expect a mute "
						"text field. If this line appears, the toggle did not "
						"recover and pressing it again is the workaround.",
						a_when);
				}
				const bool focused = g_api->Focus(
					g_view, a_options.pauseGame, a_options.disableFocusMenu);
				spdlog::info(
					"[overlay] focus issued ({}): focused={}, HasFocus={}, "
					"HasAnyActiveFocus={}, domReady={}, pauseGame={}, "
					"disableFocusMenu={} - these are the input-routing fields "
					"to check when verifying keyboard/mouse focus in-game",
					a_when, focused, g_api->HasFocus(g_view),
					g_api->HasAnyActiveFocus(), g_domReady.load(),
					a_options.pauseGame, a_options.disableFocusMenu);
				// Same-frame reads return PRE-command values (V018) - the close
				// path already logs a settled read one task-queue turn later,
				// but the OPEN path never did, which left the T011 "cannot type"
				// round without evidence of whether Focus() actually landed.
				// Symmetric settled read so both edges of the matrix have data.
				LogSettled("task after open");
			}

			void Dismiss(const FocusOptions& a_options) override
			{
				if (!Exists()) {
					return;
				}
				// Focus diagnostics around the teardown: the T008 round showed the
				// cursor getting stuck over ANOTHER plugin's Prisma view (RaceMenu -
				// Prisma UI) after this close. Root cause read from the framework
				// source (V018): public Unfocus() closes the native FocusMenu
				// singleton unconditionally and nothing refocuses the view it stole
				// focus from. Log the observable state directly so the next round is
				// evidence, not timestamp correlation.
				spdlog::info(
					"[overlay] focus state before close: HasFocus={}, HasAnyActiveFocus={}",
					g_api->HasFocus(g_view), g_api->HasAnyActiveFocus());
				// Another view has the focus and ours does not: there is nothing
				// of ours to give back, and the public Unfocus() would close the
				// focus menu that view is using (V018). Hide() alone.
				const bool takenByAnother = !g_api->HasFocus(g_view) && g_api->HasAnyActiveFocus();
				if (a_options.unfocusOnClose && takenByAnother) {
					spdlog::info(
						"[overlay] skipping Unfocus (another Prisma view has the focus now; "
						"its focus menu stays open)");
				} else if (a_options.unfocusOnClose) {
					g_api->Unfocus(g_view);
				} else {
					spdlog::info(
						"[overlay] skipping Unfocus (overlayUnfocusOnClose=false)");
				}
				g_api->Hide(g_view);
				spdlog::info(
					"[overlay] closed (view hidden, kept alive) - focus state after: "
					"HasFocus={}, HasAnyActiveFocus={}",
					g_api->HasFocus(g_view), g_api->HasAnyActiveFocus());
				// T008b round 1 showed the same-frame reads above return the
				// PRE-command values (Focus/Unfocus look asynchronous - V018). Log a
				// settled read one task-queue turn later so the matrix has usable
				// after-state data.
				LogSettled("task after close");
			}

			std::optional<bool> HeldFocus() override { return Exists() && g_api->HasFocus(g_view); }

			// Prisma's focus menu passes mouse messages on to the menu below it.
			bool MouseReachesMenus() const override { return true; }

			bool AnyFocusActive() override { return g_api && g_api->HasAnyActiveFocus(); }

			void LogSettled(const char* a_what) override
			{
				// A plain AddTask is not "later": SKSE drains its queue until
				// it is empty, so a task added from inside a task (the close
				// path is one) runs in the same drain, before Unfocus settles.
				// StartSettledRead waits real time between posts from a helper
				// thread; see Panel/SettledRead.h.
				StartSettledRead(
					[](std::function<void()> a_fn) {
						if (const auto* tasks = SKSE::GetTaskInterface()) {
							tasks->AddTask(std::move(a_fn));
						}
					},
					[a_what](int a_drains) {
						if (g_api && g_view) {
							spdlog::info(
								"[overlay] settled focus state ({}): "
								"HasFocus={}, HasAnyActiveFocus={}, drains={}",
								a_what, g_api->HasFocus(g_view), g_api->HasAnyActiveFocus(),
								a_drains);
						}
					}).detach();
			}

			void Call(const char* a_function, const char* a_arg) override
			{
				if (g_api && g_view) {
					g_api->InteropCall(g_view, a_function, a_arg);
				}
			}

			// Prisma's listener callbacks arrive on its own thread; SKSE's task
			// queue is the way to the game thread (pattern read from the Add Item
			// Menu bridge; AddTask takes a std::function<void()> -
			// SKSE/Interfaces.h:180-195).
			void RunOnGame(std::function<void()> a_task) override
			{
				SKSE::GetTaskInterface()->AddTask(std::move(a_task));
			}
		};
	}

	Backend& PrismaBackend()
	{
		static PrismaPanel s_backend;
		return s_backend;
	}

	void PrismaStart()
	{
		if (g_api) {
			return;
		}
		g_api = PRISMA_UI_API::RequestPluginAPI<PRISMA_UI_API::IVPrismaUI1>();
		if (!g_api) {
			spdlog::warn(
				"[overlay] PrismaUI API not available - is PrismaUI installed? "
				"Overlay stays off; hotkey pipeline (Numpad 1) is unaffected.");
			return;
		}
		spdlog::info(
			"[overlay] PrismaUI API acquired (view deferred to first open - "
			"no D3D/Ultralight renderer exists at kPostLoad)");
	}
}
