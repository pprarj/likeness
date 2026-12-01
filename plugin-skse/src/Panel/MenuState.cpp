// MenuState.cpp
// Likeness

#include "Panel/MenuState.h"

#include "Panel/RaceMenuShield.h"
#include "Panel/SettledRead.h"

#include <format>
#include <string>

namespace Likeness::Panel
{
	namespace
	{
		// IMenu carries no name in SE and AE; the menu map has it (UI.h:129).
		std::string MenuName(const RE::UI& a_ui, const RE::IMenu* a_menu)
		{
			for (const auto& entry : a_ui.menuMap) {
				if (entry.second.menu.get() == a_menu) {
					return entry.first.c_str();
				}
			}
			return "?";
		}

		std::string Menus()
		{
			const auto* ui = RE::UI::GetSingleton();
			if (!ui) {
				return "no UI";
			}
			std::string out;
			for (const auto& menu : ui->menuStack) {
				if (!menu) {
					continue;
				}
				const char* film = menu->uiMovie ? (menu->uiMovie->GetVisible() ? "shown" : "hidden") : "none";
				out += std::format("{}{} (depth {}, flags 0x{:X}, film {})",
					out.empty() ? "" : "; ", MenuName(*ui, menu.get()),
					static_cast<int>(menu->depthPriority), menu->menuFlags.underlying(), film);
			}
			return out.empty() ? "none" : out;
		}

		std::string Cursor()
		{
			auto* cursor = RE::MenuCursor::GetSingleton();
			if (!cursor) {
				return "none";
			}
			const auto& data = cursor->GetRuntimeData();
			return std::format("show count {} at ({:.0f}, {:.0f})",
				data.showCursorCount, data.cursorPosX, data.cursorPosY);
		}

		std::string Controls()
		{
			// The layout from 1.7.99 on is not confirmed for this class, and a
			// wrong array would be followed: not read there.
			if (REL::Module::get().version() >= REL::Version(1, 7, 99, 0)) {
				return "not read on this game version";
			}
			auto* map = RE::ControlMap::GetSingleton();
			if (!map) {
				return "none";
			}
			const auto& data = map->GetRuntimeData();
			std::string contexts;
			for (const auto id : data.contextPriorityStack) {
				contexts += std::format("{}{}", contexts.empty() ? "" : ",", static_cast<std::uint32_t>(id));
			}
			return std::format("enabled 0x{:X}, contexts [{}], text entry {}",
				data.enabledControls.underlying(), contexts, static_cast<int>(data.textEntryCount));
		}
	}

	void LogMenuState(const char* a_moment)
	{
		spdlog::info("[input] {}: cursor {} | RaceMenu mouse {} | controls {} | menu stack: {}",
			a_moment, Cursor(), RaceMenuShield::Up() ? "kept away" : "free", Controls(), Menus());
	}

	void LogMenuStateSettled(const char* a_moment)
	{
		StartSettledRead(
			[](std::function<void()> a_fn) {
				if (const auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask(std::move(a_fn));
				}
			},
			[a_moment](int) { LogMenuState(a_moment); },
			SettleOptions{ .drains = 2, .gap = std::chrono::milliseconds{ 100 } })
			.detach();
	}
}
