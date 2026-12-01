// Backend.h
// Likeness
//
// What the overlay needs from a web UI framework, and nothing else.
// Core/Overlay.cpp talks to one of these and never to a framework; each
// framework's types stay inside its own .cpp (PrismaBackend.cpp,
// MagelightBackend.cpp). Another framework is another file and one more row in
// Panel/Panel.cpp's table.
//
// Shape taken from the Lifecast's Panel/Backend.h (same author, GPL-3.0),
// cut down to what Likeness uses: one page, seven page-to-DLL listeners, a
// handful of DLL-to-page calls. Config, hotkey and open/closed state stay in
// Core/Overlay.cpp.
//
// THREADS. A page listener (Listener::fn) is called on the framework's own
// thread (Prisma's, Magelight's render thread) and must hand game-state work
// to RunOnGame(), never to SKSE's task queue directly: Magelight's contract
// forbids SKSE's queue from its render thread. Call() may be called from any
// thread; a backend that needs the game thread posts it there itself.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace Likeness::Panel
{
	// What the player's config says about focus. Passed on every call that
	// needs it, so a backend holds no config of its own.
	struct FocusOptions
	{
		bool pauseGame{ false };         // Prisma Focus(): pauseGame
		bool disableFocusMenu{ false };  // Prisma Focus(): disableFocusMenu
		bool unfocusOnClose{ true };     // Prisma only: close the view without Unfocus when false
	};

	// A page-to-DLL entry: window.<name>(string) on the page.
	using ListenerFn = void (*)(const char* a_arg);

	struct Listener
	{
		const char* name;
		ListenerFn  fn;
	};

	// Notifications from the framework. Either may be null.
	struct Events
	{
		// The page loaded far enough to receive a call. Prisma: on the
		// framework's thread; Magelight: on the game thread.
		void (*onDomReady)();
		// The framework took the keyboard away from the panel while the
		// overlay wanted it (Magelight: UI mode left). Game thread. Prisma
		// gives no such notice: Overlay polls HeldFocus() there.
		void (*onFocusLost)();
	};

	class Backend
	{
	public:
		// "prisma", "magelight": the value of the "backend" setting that
		// forces this one, and the tag of its log lines.
		virtual const char* Name() const = 0;

		// The framework's name as the player knows it ("Prisma UI").
		virtual const char* Framework() const = 0;

		// The page this backend opens, relative to the game folder. Present
		// only in the package made for this backend: its presence is what
		// makes the backend a candidate under "auto".
		virtual const char* PanelFile() const = 0;

		// The framework is loaded and answered its API.
		virtual bool Available() = 0;

		// Another backend was chosen: let go of whatever was registered with
		// the framework at startup. Called once, at the choice.
		virtual void StandDown() {}

		// Creates the page hidden and registers the listeners. Once: shown and
		// hidden after that, never destroyed and re-created. False when the
		// framework refused.
		virtual bool Create(const Listener* a_listeners, std::size_t a_count, const Events& a_events) = 0;

		// Created, and the framework has not shut down since.
		virtual bool Exists() const = 0;

		// The page has loaded far enough to receive a call.
		virtual bool PageReady() = 0;

		// Shows the page (the opening of the overlay; logs the framework's
		// focus state just before).
		virtual void Present() = 0;

		// Issues the focus command now (page ready). a_when is for the log.
		virtual void Focus(const FocusOptions& a_options, const char* a_when) = 0;

		// Gives the keyboard back and hides the page; kept alive.
		virtual void Dismiss(const FocusOptions& a_options) = 0;

		// Does THIS view hold the focus, for a framework that gives no notice
		// when it is taken away (Panel/FocusWatch.h). Empty: the framework
		// reports the loss itself through Events::onFocusLost. Game thread.
		virtual std::optional<bool> HeldFocus() { return std::nullopt; }

		// The framework lets the mouse through to the game's menus while the
		// panel has it, so the menu underneath needs RaceMenuShield.
		virtual bool MouseReachesMenus() const { return false; }

		// Does ANY view of the framework hold the keyboard (not just ours).
		virtual bool AnyFocusActive() = 0;

		// One log line with the framework's view of the page, taken one
		// task-queue turn after the call it follows (the same-frame read is
		// stale). Game thread.
		virtual void LogSettled(const char* a_what) = 0;

		// Calls window.<a_function>(a_arg) on the page. Any thread.
		virtual void Call(const char* a_function, const char* a_arg) = 0;

		// Runs a_task on the game thread, from any thread.
		virtual void RunOnGame(std::function<void()> a_task) = 0;

	protected:
		~Backend() = default;
	};

	Backend& PrismaBackend();
	Backend& MagelightBackend();

	// kPostLoad: asks Prisma UI for its API (all SKSE plugins are loaded; the
	// framework's header recommends this moment). Idempotent.
	void PrismaStart();

	// kInputLoaded, and again from ChooseBackend if the first call did not
	// take: asks Magelight UI for its API v4 and registers the mod.
	void MagelightStart(const char* a_moment);

	// kDataLoaded: picks the backend from the "backend" setting ("auto",
	// "prisma", "magelight"), stands the others down and logs which one won
	// and why. Null when none can draw the panel. Idempotent: later calls
	// return the same choice.
	Backend* ChooseBackend(const std::string& a_setting);
}
