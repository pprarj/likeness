// Panel.cpp
// Likeness
//
// Which backend draws the overlay. Choice logic after the Lifecast's
// Panel::Choose (same author, GPL-3.0), for two backends.

#include "Panel/Backend.h"

#include <array>
#include <filesystem>

namespace Likeness::Panel
{
	namespace
	{
		// The order is the choice under "auto": the first whose page is
		// installed and whose framework answered. Magelight first: the panel
		// is a text field, and a typed key leaked to another mod's hotkey 0 of
		// 5 times on Magelight and 5 of 5 on Prisma (measured in the Lifecast).
		// A new backend is a row here and a file of its own.
		struct Row
		{
			const char* name;
			Backend& (*get)();
		};

		constexpr std::array<Row, 2> kTable{ {
			{ "magelight", &MagelightBackend },
			{ "prisma", &PrismaBackend },
		} };

		Backend* g_backend = nullptr;
		bool     g_chosen = false;

		// The backend's page is in this install: the package was made for it.
		bool PagePresent(Backend& a_backend)
		{
			std::error_code ec;
			return std::filesystem::exists(a_backend.PanelFile(), ec);
		}
	}

	Backend* ChooseBackend(const std::string& a_setting)
	{
		if (g_chosen) {
			return g_backend;
		}
		g_chosen = true;

		// The second chance Magelight's registration gets, for an install
		// where it was not ready at kInputLoaded.
		MagelightStart("kDataLoaded");

		std::string answered;
		for (const auto& row : kTable) {
			auto&      b = row.get();
			const bool page = PagePresent(b);
			const bool ok = b.Available();
			answered += fmt::format("{}{} {}/{}", answered.empty() ? "" : ", ", row.name, page ? "page" : "no page",
				ok ? "answered" : "absent");
		}

		const Row* forced = nullptr;
		if (a_setting != "auto") {
			for (const auto& row : kTable) {
				if (a_setting == row.name) {
					forced = &row;
				}
			}
		}

		// The one that is missing, when nothing is chosen: the forced one, or
		// under "auto" the first backend whose page this install has.
		Backend* missing = nullptr;
		if (forced) {
			auto& b = forced->get();
			if (b.Available()) {
				g_backend = &b;
			} else {
				missing = &b;
			}
		} else {
			for (const auto& row : kTable) {
				auto& b = row.get();
				if (!PagePresent(b)) {
					continue;
				}
				if (!missing) {
					missing = &b;
				}
				if (b.Available()) {
					g_backend = &b;
					missing = nullptr;
					break;
				}
			}
		}

		for (const auto& row : kTable) {
			if (&row.get() != g_backend) {
				row.get().StandDown();
			}
		}

		if (g_backend) {
			spdlog::info("[panel] backend: setting \"{}\" ({}) -> {}", a_setting, answered, g_backend->Name());
			if (!PagePresent(*g_backend)) {
				spdlog::warn("[panel] the chosen backend's page is not installed ({}) - the panel will be empty",
					g_backend->PanelFile());
			}
			return g_backend;
		}

		if (missing) {
			spdlog::warn("[panel] backend: setting \"{}\" ({}) -> none: {} is not loaded or did not answer - no overlay",
				a_setting, answered, missing->Framework());
		} else {
			spdlog::warn("[panel] backend: setting \"{}\" ({}) -> none: no page of any backend is installed - no overlay",
				a_setting, answered);
		}
		return nullptr;
	}
}
