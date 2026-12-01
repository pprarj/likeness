#include "Packs.h"

#include "ParserVocab.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>

namespace Likeness::Packs
{
    namespace
    {
        constexpr int kFormatVersion = 1;
        constexpr int kAxisCount     = 18;

        std::string Lower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char a_ch) { return static_cast<char>(std::tolower(a_ch)); });
            return a_text;
        }

        // Plugin file name of a "Plugin.esm|XXXXXX" identifier.
        std::string PluginOf(const std::string& a_formIdentifier)
        {
            const auto bar = a_formIdentifier.find('|');
            return Lower(bar == std::string::npos ? a_formIdentifier
                                                  : a_formIdentifier.substr(0, bar));
        }

        // Every plugin file name the catalog mentions, lowercased.
        std::set<std::string> PluginsOf(const CatalogModel::Catalog& a_catalog)
        {
            std::set<std::string> plugins;
            for (const auto& part : a_catalog.headParts) {
                plugins.insert(PluginOf(part.formIdentifier));
            }
            for (const auto& color : a_catalog.colors) {
                plugins.insert(PluginOf(color.formIdentifier));
            }
            for (const auto& race : a_catalog.races) {
                plugins.insert(PluginOf(race.formIdentifier));
            }
            return plugins;
        }

        bool ReadString(const Json& a_object, const char* a_key, std::string& a_out,
            std::string& a_error)
        {
            const auto it = a_object.find(a_key);
            if (it == a_object.end() || !it->is_string() || it->get<std::string>().empty()) {
                a_error = std::format("'{}' missing or not a non-empty string", a_key);
                return false;
            }
            a_out = it->get<std::string>();
            return true;
        }

        bool ReadNumber(const Json& a_object, const char* a_key, double& a_out,
            std::string& a_error)
        {
            const auto it = a_object.find(a_key);
            if (it == a_object.end() || !it->is_number() ||
                !std::isfinite(it->get<double>())) {
                a_error = std::format("'{}' missing or not a finite number", a_key);
                return false;
            }
            a_out = it->get<double>();
            return true;
        }

        bool ReadStringList(const Json& a_object, const char* a_key,
            std::vector<std::string>& a_out, std::string& a_error)
        {
            const auto it = a_object.find(a_key);
            if (it == a_object.end()) {
                return true;  // optional
            }
            if (!it->is_array()) {
                a_error = std::format("'{}' is not an array", a_key);
                return false;
            }
            for (const auto& item : *it) {
                if (!item.is_string() || item.get<std::string>().empty()) {
                    a_error = std::format("'{}' holds a non-string or empty entry", a_key);
                    return false;
                }
                a_out.push_back(item.get<std::string>());
            }
            return true;
        }

        // The whole document is validated before anything is kept: a half
        // pack would change descriptor behavior without saying so.
        bool ParsePack(const Json& a_document, Pack& a_pack, std::string& a_error)
        {
            if (!a_document.is_object()) {
                a_error = "not a JSON object";
                return false;
            }
            const auto version = a_document.find("version");
            if (version == a_document.end() || !version->is_number_integer() ||
                version->get<int>() != kFormatVersion) {
                a_error = std::format("'version' must be {}", kFormatVersion);
                return false;
            }
            if (!ReadString(a_document, "name", a_pack.name, a_error)) {
                return false;
            }
            if (const auto it = a_document.find("priority"); it != a_document.end()) {
                if (!it->is_number_integer()) {
                    a_error = "'priority' is not an integer";
                    return false;
                }
                a_pack.priority = it->get<int>();
            }
            if (const auto it = a_document.find("vocabulary"); it != a_document.end()) {
                if (!it->is_boolean()) {
                    a_error = "'vocabulary' is not a boolean";
                    return false;
                }
                a_pack.vocabulary = it->get<bool>();
            }

            if (const auto it = a_document.find("activation"); it != a_document.end()) {
                if (!it->is_object()) {
                    a_error = "'activation' is not an object";
                    return false;
                }
                if (const auto sex = it->find("sex"); sex != it->end()) {
                    if (!sex->is_string()) {
                        a_error = "'activation.sex' is not a string";
                        return false;
                    }
                    a_pack.activation.sex = Lower(sex->get<std::string>());
                    if (a_pack.activation.sex != "any" && a_pack.activation.sex != "female" &&
                        a_pack.activation.sex != "male") {
                        a_error = "'activation.sex' must be any, female or male";
                        return false;
                    }
                }
                if (!ReadStringList(*it, "plugins_any", a_pack.activation.pluginsAny, a_error) ||
                    !ReadStringList(*it, "sliders_any", a_pack.activation.slidersAny, a_error)) {
                    return false;
                }
                for (auto& plugin : a_pack.activation.pluginsAny) {
                    plugin = Lower(plugin);
                }
            }

            if (const auto it = a_document.find("vanilla"); it != a_document.end()) {
                if (!it->is_array()) {
                    a_error = "'vanilla' is not an array";
                    return false;
                }
                for (const auto& row : *it) {
                    VanillaRow out;
                    double     axis = 0.0;
                    if (!row.is_object() || !ReadString(row, "descriptor", out.descriptor, a_error) ||
                        !ReadNumber(row, "axis", axis, a_error) ||
                        !ReadNumber(row, "weight", out.weight, a_error)) {
                        if (a_error.empty()) {
                            a_error = "a 'vanilla' row is not an object";
                        }
                        return false;
                    }
                    if (axis != std::floor(axis) || axis < 0 || axis >= kAxisCount) {
                        a_error = std::format("vanilla row '{}': axis {} is not 0..{}",
                            out.descriptor, axis, kAxisCount - 1);
                        return false;
                    }
                    out.axis = static_cast<int>(axis);
                    a_pack.vanilla.push_back(std::move(out));
                }
            }

            if (const auto it = a_document.find("extended"); it != a_document.end()) {
                if (!it->is_array()) {
                    a_error = "'extended' is not an array";
                    return false;
                }
                for (const auto& row : *it) {
                    ExtendedRow out;
                    if (!row.is_object() || !ReadString(row, "descriptor", out.descriptor, a_error) ||
                        !ReadString(row, "slider", out.slider, a_error) ||
                        !ReadNumber(row, "scale", out.scale, a_error) ||
                        !ReadNumber(row, "limit", out.limit, a_error)) {
                        if (a_error.empty()) {
                            a_error = "an 'extended' row is not an object";
                        }
                        return false;
                    }
                    if (out.limit <= 0.0) {
                        a_error = std::format("extended row '{}'/'{}': limit must be > 0",
                            out.descriptor, out.slider);
                        return false;
                    }
                    a_pack.extended.push_back(std::move(out));
                }
            }

            if (const auto it = a_document.find("limits"); it != a_document.end()) {
                if (!it->is_array()) {
                    a_error = "'limits' is not an array";
                    return false;
                }
                for (const auto& row : *it) {
                    LimitRow out;
                    if (!row.is_object() || !ReadString(row, "slider", out.slider, a_error) ||
                        !ReadNumber(row, "limit", out.limit, a_error)) {
                        if (a_error.empty()) {
                            a_error = "a 'limits' row is not an object";
                        }
                        return false;
                    }
                    if (out.limit <= 0.0) {
                        a_error = std::format("limits row '{}': limit must be > 0", out.slider);
                        return false;
                    }
                    a_pack.limits.push_back(std::move(out));
                }
            }

            if (const auto it = a_document.find("hair_length"); it != a_document.end()) {
                if (!it->is_array()) {
                    a_error = "'hair_length' is not an array";
                    return false;
                }
                for (const auto& row : *it) {
                    HairLengthRow out;
                    if (!row.is_object() || !ReadString(row, "plugin", out.plugin, a_error) ||
                        !ReadString(row, "editor_id", out.editorID, a_error) ||
                        !ReadNumber(row, "zmin", out.zmin, a_error)) {
                        if (a_error.empty()) {
                            a_error = "a 'hair_length' row is not an object";
                        }
                        return false;
                    }
                    if (row.contains("thickness")) {
                        double thickness = 0.0;
                        if (!ReadNumber(row, "thickness", thickness, a_error)) {
                            return false;
                        }
                        if (thickness < 0.0) {
                            a_error = std::format("hair_length row '{}': thickness must be >= 0",
                                out.editorID);
                            return false;
                        }
                        out.thickness = thickness;
                    }
                    auto key = HairLengthKey(out.plugin, out.editorID);
                    if (a_pack.hairLength.contains(key)) {
                        a_error = std::format("hair_length row '{}' / '{}' appears twice",
                            out.plugin, out.editorID);
                        return false;
                    }
                    a_pack.hairLength.emplace(std::move(key), std::move(out));
                }
            }

            return ReadStringList(a_document, "known", a_pack.known, a_error);
        }

        std::string OriginOf(const Pack& a_pack)
        {
            return a_pack.name == "core" ? std::string(kOriginTable) : "pack:" + a_pack.name;
        }

        bool EqualsNoCase(const std::string& a_lhs, const std::string& a_rhs)
        {
            return Lower(a_lhs) == Lower(a_rhs);
        }

        bool Activated(const Pack& a_pack, const std::set<std::string>& a_plugins,
            const CatalogModel::RaceSexData& a_sexData, bool a_female)
        {
            const auto& activation = a_pack.activation;
            if (activation.sex == "female" && !a_female) {
                return false;
            }
            if (activation.sex == "male" && a_female) {
                return false;
            }
            if (!activation.pluginsAny.empty()) {
                const bool any = std::any_of(activation.pluginsAny.begin(),
                    activation.pluginsAny.end(), [&](const std::string& a_needle) {
                        return std::any_of(a_plugins.begin(), a_plugins.end(),
                            [&](const std::string& a_plugin) {
                                return a_plugin.find(a_needle) != std::string::npos;
                            });
                    });
                if (!any) {
                    return false;
                }
            }
            if (!activation.slidersAny.empty()) {
                const bool any = std::any_of(activation.slidersAny.begin(),
                    activation.slidersAny.end(), [&](const std::string& a_slider) {
                        return a_sexData.HasExtendedSlider(a_slider);
                    });
                if (!any) {
                    return false;
                }
            }
            return true;
        }

        struct RuntimeState
        {
            std::mutex             mutex;
            std::optional<PackSet> overrideSet;
            PackSet                loaded;
            bool                   isLoaded{ false };
        };
        RuntimeState& State()
        {
            static RuntimeState state;
            return state;
        }
    }

    bool AddPackJson(PackSet& a_set, const std::string& a_source, const Json& a_document)
    {
        Pack        pack;
        std::string error;
        if (!ParsePack(a_document, pack, error)) {
            a_set.loadLog.push_back(std::format("{}: invalid pack - {} - skipped", a_source, error));
            return false;
        }
        if (std::any_of(a_set.packs.begin(), a_set.packs.end(),
                [&](const Pack& a_other) { return a_other.name == pack.name; })) {
            a_set.loadLog.push_back(std::format(
                "{}: a pack named '{}' is already loaded - skipped", a_source, pack.name));
            return false;
        }
        a_set.loadLog.push_back(std::format(
            "{}: pack '{}' - {} vanilla, {} extended, {} limits, {} known, {} hair length", a_source,
            pack.name, pack.vanilla.size(), pack.extended.size(), pack.limits.size(),
            pack.known.size(), pack.hairLength.size()));
        a_set.packs.push_back(std::move(pack));
        std::stable_sort(a_set.packs.begin(), a_set.packs.end(),
            [](const Pack& a_lhs, const Pack& a_rhs) {
                return a_lhs.priority != a_rhs.priority ? a_lhs.priority < a_rhs.priority
                                                        : a_lhs.name < a_rhs.name;
            });
        return true;
    }

    PackSet LoadFromPath(const std::string& a_path)
    {
        PackSet set;

        std::error_code                    errorCode;
        std::vector<std::filesystem::path> files;
        if (std::filesystem::is_directory(a_path, errorCode)) {
            for (const auto& entry : std::filesystem::directory_iterator(a_path, errorCode)) {
                if (entry.is_regular_file() && Lower(entry.path().extension().string()) == ".json") {
                    files.push_back(entry.path());
                }
            }
            std::sort(files.begin(), files.end());
            if (files.empty()) {
                set.loadLog.push_back(std::format("{}: no pack files found", a_path));
            }
        } else if (std::filesystem::is_regular_file(a_path, errorCode)) {
            files.emplace_back(a_path);
        } else {
            set.loadLog.push_back(std::format("{}: not found", a_path));
            return set;
        }

        for (const auto& file : files) {
            std::ifstream stream(file, std::ios::binary);
            if (!stream) {
                set.loadLog.push_back(std::format("{}: cannot open - skipped", file.string()));
                continue;
            }
            std::ostringstream text;
            text << stream.rdbuf();
            const auto document = Json::parse(text.str(), nullptr, false);
            if (document.is_discarded()) {
                set.loadLog.push_back(std::format("{}: not valid JSON - skipped", file.string()));
                continue;
            }
            AddPackJson(set, file.string(), document);
        }
        return set;
    }

    const PackSet& RuntimePacks()
    {
        auto&           state = State();
        std::lock_guard lock(state.mutex);
        if (state.overrideSet) {
            return *state.overrideSet;
        }
        if (!state.isLoaded) {
            state.loaded   = LoadFromPath("Data/SKSE/Plugins/Likeness/packs");
            state.isLoaded = true;
        }
        return state.loaded;
    }

    void SetRuntimeOverride(PackSet a_set)
    {
        auto&           state = State();
        std::lock_guard lock(state.mutex);
        state.overrideSet = std::move(a_set);
    }

    std::string HairLengthKey(const std::string& a_plugin, const std::string& a_editorID)
    {
        return Lower(a_plugin) + "|" + Lower(a_editorID);
    }

    const HairLengthRow* PackSet::FindHairLength(const std::string& a_plugin,
        const std::string& a_editorID) const
    {
        const auto key = HairLengthKey(a_plugin, a_editorID);
        for (auto pack = packs.rbegin(); pack != packs.rend(); ++pack) {
            if (const auto it = pack->hairLength.find(key); it != pack->hairLength.end()) {
                return &it->second;
            }
        }
        return nullptr;
    }

    std::size_t PackSet::HairLengthCount() const
    {
        std::set<std::string> keys;
        for (const auto& pack : packs) {
            for (const auto& [key, row] : pack.hairLength) {
                keys.insert(key);
            }
        }
        return keys.size();
    }

    bool Active::HasVanilla(const std::string& a_name) const
    {
        return std::any_of(vanilla.begin(), vanilla.end(),
            [&](const VanillaRow& a_row) { return a_row.descriptor == a_name; });
    }

    bool Active::HasExtended(const std::string& a_name) const
    {
        return std::any_of(extended.begin(), extended.end(),
            [&](const ActiveExtended& a_row) { return a_row.descriptor == a_name; });
    }

    bool Active::HasDescriptor(const std::string& a_name) const
    {
        return HasVanilla(a_name) || HasExtended(a_name);
    }

    bool Active::CoversSlider(const std::string& a_slider) const
    {
        if (limits.contains(a_slider)) {
            return true;
        }
        return std::any_of(extended.begin(), extended.end(),
            [&](const ActiveExtended& a_row) { return a_row.slider == a_slider; });
    }

    bool Active::IsKnown(const std::string& a_slider) const
    {
        const auto lowered = Lower(a_slider);
        // namespace = everything up to and including the first '_'
        const auto underscore = lowered.find('_');
        const auto ns = underscore == std::string::npos ? std::string()
                                                        : lowered.substr(0, underscore + 1);
        for (const auto& entry : known) {
            const auto pattern = Lower(entry);
            if (pattern.empty()) {
                continue;
            }
            if (pattern.front() == '*') {
                // "*Goam_": any namespace that ends with "goam_"
                const auto suffix = pattern.substr(1);
                if (!ns.empty() && ns.ends_with(suffix)) {
                    return true;
                }
            } else if (lowered.starts_with(pattern)) {
                return true;
            }
        }
        return false;
    }

    Active Activate(const PackSet& a_set, const CatalogModel::Catalog& a_catalog,
        const CatalogModel::RaceSexData& a_sexData, bool a_female)
    {
        Active active;
        const auto plugins = PluginsOf(a_catalog);
        for (const auto& pack : a_set.packs) {
            // A hair length pack (K10j) has no descriptor content: its rows
            // name their own hairs and are read by Core/HairLength.
            const bool hairOnly = !pack.hairLength.empty() && pack.vanilla.empty() &&
                                  pack.extended.empty() && pack.limits.empty() &&
                                  pack.known.empty();
            if (hairOnly || !Activated(pack, plugins, a_sexData, a_female)) {
                continue;
            }
            active.packNames.push_back(pack.name);
            if (pack.name != "core" &&
                (!pack.vanilla.empty() || !pack.extended.empty() || !pack.limits.empty())) {
                active.contributing.push_back(pack.name);
            }
            const auto origin = OriginOf(pack);

            for (const auto& row : pack.vanilla) {
                const auto same = std::find_if(active.vanilla.begin(), active.vanilla.end(),
                    [&](const VanillaRow& a_old) {
                        return a_old.descriptor == row.descriptor && a_old.axis == row.axis;
                    });
                if (same != active.vanilla.end()) {
                    *same = row;
                } else {
                    active.vanilla.push_back(row);
                }
            }
            for (const auto& row : pack.extended) {
                const ActiveExtended merged{ row.descriptor, row.slider, row.scale, row.limit, origin };
                const auto same = std::find_if(active.extended.begin(), active.extended.end(),
                    [&](const ActiveExtended& a_old) {
                        return a_old.descriptor == row.descriptor && a_old.slider == row.slider;
                    });
                if (same != active.extended.end()) {
                    *same = merged;
                } else {
                    active.extended.push_back(merged);
                }
            }
            for (const auto& row : pack.limits) {
                active.limits[row.slider] = { row.limit, origin };
            }
            for (const auto& entry : pack.known) {
                if (std::none_of(active.known.begin(), active.known.end(),
                        [&](const std::string& a_old) { return EqualsNoCase(a_old, entry); })) {
                    active.known.push_back(entry);
                }
            }
        }
        return active;
    }

    namespace
    {
        // "eyes" -> "eye", "lips" -> "lip"; "jaws" stays plural-folded the same
        // way, "glass" and short words are left alone.
        std::string Fold(const std::string& a_token)
        {
            if (a_token.size() >= 4 && a_token.back() == 's' &&
                a_token[a_token.size() - 2] != 's') {
                return a_token.substr(0, a_token.size() - 1);
            }
            return a_token;
        }

        std::string KeyOf(std::vector<std::string> a_tokens)
        {
            if (a_tokens.size() < 2) {
                return {};
            }
            for (auto& token : a_tokens) {
                token = Fold(token);
            }
            std::sort(a_tokens.begin(), a_tokens.end());
            std::string key;
            for (const auto& token : a_tokens) {
                key += (key.empty() ? "" : " ") + token;
            }
            return key;
        }
    }

    std::string DescriptorTokenKey(const std::string& a_descriptor)
    {
        return KeyOf(ParserVocab::Tokenize(a_descriptor));
    }

    std::string SliderTokenKey(const std::string& a_slider)
    {
        const auto underscore = a_slider.find('_');
        if (underscore != std::string::npos && underscore + 1 < a_slider.size()) {
            return KeyOf(ParserVocab::Tokenize(a_slider.substr(underscore + 1)));
        }
        auto tokens = ParserVocab::Tokenize(a_slider);
        // two-letter sorting prefix glued to the name ("DILeftEyeRotation")
        if (underscore == std::string::npos && tokens.size() >= 3 && tokens.front().size() == 2) {
            tokens.erase(tokens.begin());
        }
        return KeyOf(std::move(tokens));
    }

    std::vector<std::string> VocabularyDescriptors(const PackSet& a_set)
    {
        std::vector<std::string> names;
        const auto add = [&](const std::string& a_name) {
            if (std::find(names.begin(), names.end(), a_name) == names.end()) {
                names.push_back(a_name);
            }
        };
        for (const auto& pack : a_set.packs) {
            if (!pack.vocabulary) {
                continue;
            }
            for (const auto& row : pack.vanilla) {
                add(row.descriptor);
            }
            for (const auto& row : pack.extended) {
                add(row.descriptor);
            }
        }
        return names;
    }
}
