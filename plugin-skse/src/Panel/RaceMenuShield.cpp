// RaceMenuShield.cpp
// Likeness

#include "Panel/RaceMenuShield.h"

#include "Panel/MouseShield.h"

#include <atomic>
#include <mutex>

namespace Likeness::Panel::RaceMenuShield
{
	namespace
	{
		using ProcessMessageFn = RE::UI_MESSAGE_RESULTS (*)(RE::IMenu*, RE::UIMessage&);
		using Kind = MouseShield::Kind;

		// IMenu::ProcessMessage, IMenu.h:79 (slot 04 in SE and AE).
		constexpr std::size_t kProcessMessageSlot = 0x04;

		std::atomic<std::uintptr_t> g_original{ 0 };
		std::mutex                  g_mutex;  // g_shield
		MouseShield                 g_shield;

		// True and the kind when the event is the mouse (GFxEvent.h:14-33).
		bool MouseKind(const RE::GFxEvent& a_event, Kind& a_kind)
		{
			using Type = RE::GFxEvent::EventType;
			switch (a_event.type.get()) {
			case Type::kMouseMove:
				a_kind = Kind::kMove;
				return true;
			case Type::kMouseDown:
				a_kind = Kind::kDown;
				return true;
			case Type::kMouseUp:
				a_kind = Kind::kUp;
				return true;
			case Type::kMouseWheel:
				a_kind = Kind::kWheel;
				return true;
			default:
				return false;
			}
		}

		bool Keep(const RE::UIMessage& a_message)
		{
			if (a_message.type == RE::UI_MESSAGE_TYPE::kScaleformEvent && a_message.data) {
				const auto* data = static_cast<const RE::BSUIScaleformData*>(a_message.data);
				Kind        kind{};
				if (data->scaleformEvent && MouseKind(*data->scaleformEvent, kind)) {
					const auto* mouse = static_cast<const RE::GFxMouseEvent*>(data->scaleformEvent);
					std::lock_guard lock(g_mutex);
					return g_shield.Keep(kind, mouse->button);
				}
			}
			if (a_message.type == RE::UI_MESSAGE_TYPE::kScaleformEvent ||
				a_message.type == RE::UI_MESSAGE_TYPE::kUserEvent) {
				std::lock_guard lock(g_mutex);
				g_shield.Other();
			}
			return false;
		}

		RE::UI_MESSAGE_RESULTS ProcessMessageHook(RE::IMenu* a_menu, RE::UIMessage& a_message)
		{
			// ASSUMPTION: the mouse reaches this menu as kScaleformEvent messages
			// and by no other way. The counts in the Lower() line prove or deny it.
			if (Keep(a_message)) {
				return RE::UI_MESSAGE_RESULTS::kHandled;
			}
			return reinterpret_cast<ProcessMessageFn>(g_original.load())(a_menu, a_message);
		}
	}

	bool Install()
	{
		auto* ui = RE::UI::GetSingleton();
		if (!ui) {
			return false;
		}
		const auto menu = ui->GetMenu(RE::RaceSexMenu::MENU_NAME);
		if (!menu) {
			return false;
		}
		if (g_original.load()) {
			return true;
		}
		// The table of the live object, not the address library's: there is no
		// id to be wrong on a runtime nobody measured.
		const auto table = *reinterpret_cast<const std::uintptr_t*>(menu.get());
		const auto original = *reinterpret_cast<const std::uintptr_t*>(
			table + sizeof(void*) * kProcessMessageSlot);
		if (!original) {
			spdlog::warn("[shield] the RaceSex Menu has no ProcessMessage - mouse not shielded");
			return false;
		}
		// Published before the write: the hook may run right after it.
		g_original = original;
		REL::Relocation<std::uintptr_t> vtable{ table };
		vtable.write_vfunc(kProcessMessageSlot, &ProcessMessageHook);
		spdlog::info("[shield] RaceSex Menu ProcessMessage hooked (table 0x{:X})", table);
		return true;
	}

	void Raise(const char* a_why)
	{
		if (!g_original.load()) {
			return;
		}
		{
			std::lock_guard lock(g_mutex);
			if (g_shield.Up()) {
				return;
			}
			g_shield.Raise();
		}
		spdlog::info("[shield] the mouse is kept from RaceMenu ({})", a_why);
	}

	void Lower(const char* a_why)
	{
		MouseShield::Counts seen;
		{
			std::lock_guard lock(g_mutex);
			if (!g_shield.Up()) {
				return;
			}
			g_shield.Lower();
			seen = g_shield.Seen();
		}
		spdlog::info(
			"[shield] the mouse goes to RaceMenu again ({}): kept from it move {}, down {}, "
			"up {}, wheel {}; passed on {} releases and {} other events",
			a_why, seen.Kept(Kind::kMove), seen.Kept(Kind::kDown), seen.Kept(Kind::kUp),
			seen.Kept(Kind::kWheel), seen.passedReleases, seen.passedOther);
	}

	bool Up()
	{
		std::lock_guard lock(g_mutex);
		return g_shield.Up();
	}
}
