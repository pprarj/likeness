#include "PresetFiles.h"

namespace Likeness::Core::PresetFiles
{
    std::filesystem::path PathIn(const std::filesystem::path& a_dir, const std::string& a_baseName)
    {
        return a_dir / (a_baseName + ".jslot");
    }

    PresetLifetime::FileState Stat(const std::filesystem::path& a_path)
    {
        PresetLifetime::FileState state;
        std::error_code           ec;
        if (!std::filesystem::is_regular_file(a_path, ec) || ec) {
            return state;
        }
        const auto size = std::filesystem::file_size(a_path, ec);
        if (ec) {
            return state;
        }
        const auto time = std::filesystem::last_write_time(a_path, ec);
        if (ec) {
            return state;
        }
        state.exists      = true;
        state.stamp.size  = size;
        state.stamp.mtime = static_cast<std::int64_t>(time.time_since_epoch().count());
        return state;
    }

    PresetLifetime::StatFn StatIn(const std::filesystem::path& a_dir)
    {
        return [a_dir](const std::string& a_name) { return Stat(PathIn(a_dir, a_name)); };
    }
}
