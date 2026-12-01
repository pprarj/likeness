#pragma once

// What the presets folder says about one preset file: the filesystem half of
// Core/PresetLifetime (D111, D135). No engine: the plugin's Applier and the
// end-to-end case of preset_lifetime_tests use the same read.

#include "PresetLifetime.h"

#include <filesystem>
#include <string>

namespace Likeness::Core::PresetFiles
{
    // a_dir / (a_baseName + ".jslot")
    [[nodiscard]] std::filesystem::path PathIn(const std::filesystem::path& a_dir,
        const std::string& a_baseName);

    // Exists, size and modification time of one regular file. Not a regular
    // file, or any error reading it: exists = false.
    [[nodiscard]] PresetLifetime::FileState Stat(const std::filesystem::path& a_path);

    // A StatFn over the presets in a_dir, by base name.
    [[nodiscard]] PresetLifetime::StatFn StatIn(const std::filesystem::path& a_dir);
}
