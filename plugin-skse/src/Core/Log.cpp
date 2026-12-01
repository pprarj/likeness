// Log.cpp
// Likeness
//
// Implementation of the plugin logger. Pattern copied from the sibling
// project Lodestone-dll (src/Core/Log.cpp), same file name/destination
// convention.

#include "Log.h"

#include "Version.h"

#include <spdlog/sinks/basic_file_sink.h>

#include <filesystem>
#include <format>

namespace Likeness::Core::Log
{
	bool Init()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			// No log directory - nothing to write to, and no way to report it.
			return false;
		}

		*path /= std::format("{}.log", Version::kProjectName);

		// Keep exactly one previous session as .log.1: the truncate flag
		// below wipes the file on every game launch, which destroyed the
		// T011 baseline round before it could be compared against the
		// failing one. One generation is enough for the compare-two-rounds
		// workflow; errors are swallowed because logging must never stop
		// the plugin from loading.
		std::error_code ec;
		if (std::filesystem::exists(*path, ec)) {
			auto previous = *path;
			previous += ".1";
			std::filesystem::remove(previous, ec);
			std::filesystem::rename(*path, previous, ec);
		}

		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));

		// The write path is not yet visible in-game (the project rules -
		// all in-game testing is deferred to the final phase), so the log is
		// the only evidence of what the spike actually did. Trace level even
		// in release builds until the applicator leaves the spike stage.
		log->set_level(spdlog::level::trace);
		log->flush_on(spdlog::level::trace);

		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v");

		return true;
	}

	void Flush()
	{
		// Logging must never throw into a caller (spdlog reports its own
		// errors through its error handler, never as an exception here).
		if (const auto logger = spdlog::default_logger()) {
			logger->flush();
		}
	}
}
