// Log.h
// Likeness
//
// Owns the plugin's spdlog setup, so every module logs the same way to the
// same file without knowing the details. Pattern copied from the sibling
// project Lodestone-dll.
//
// Log file: Documents/My Games/Skyrim Special Edition/SKSE/Likeness.log
//
// Usage from any module (spdlog is pulled in by PCH.h):
//     spdlog::info("something happened: {}", value);

#pragma once

namespace Likeness::Core::Log
{
	// Initializes the plugin log file and installs it as the default logger.
	// Must be called once, first thing in SKSEPluginLoad, before any spdlog:: call.
	//
	// Returns false if the SKSE log directory could not be resolved. In that
	// case there is no point continuing blind - the caller should abort load.
	bool Init();

	// Writes what the logger holds to the file now (K10j, B19). The logger
	// already flushes on every line (Init); this is the explicit close of an
	// operation - Generate, Random, Save as, the API's preset, the RaceMenu
	// close - so the file is complete when the operation returns, whatever a
	// later change does to the flush level.
	void Flush();

	// Flushes when the scope ends, on every return path.
	struct FlushAtExit
	{
		FlushAtExit() = default;
		FlushAtExit(const FlushAtExit&) = delete;
		FlushAtExit& operator=(const FlushAtExit&) = delete;
		~FlushAtExit() { Flush(); }
	};
}
