#include "SliderCatalog.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace Likeness::SliderCatalog
{
    namespace
    {
        std::string Trim(const std::string& a_text)
        {
            const auto begin = a_text.find_first_not_of(" \t\r\n");
            if (begin == std::string::npos) {
                return {};
            }
            const auto end = a_text.find_last_not_of(" \t\r\n");
            return a_text.substr(begin, end - begin + 1);
        }

        bool StartsWithNoCase(const std::string& a_text, const char* a_prefix)
        {
            for (std::size_t i = 0; a_prefix[i] != '\0'; ++i) {
                if (i >= a_text.size() ||
                    std::tolower(static_cast<unsigned char>(a_text[i])) !=
                        std::tolower(static_cast<unsigned char>(a_prefix[i]))) {
                    return false;
                }
            }
            return true;
        }

        // Strips a UTF-8 BOM if present and iterates physical lines.
        std::vector<std::string> Lines(const std::string& a_text)
        {
            std::string text = a_text;
            if (text.size() >= 3 && text[0] == '\xEF' && text[1] == '\xBB' &&
                text[2] == '\xBF') {
                text.erase(0, 3);
            }
            std::vector<std::string> out;
            std::istringstream       stream(text);
            std::string              line;
            while (std::getline(stream, line)) {
                out.push_back(line);
            }
            return out;
        }
    }

    std::map<std::string, std::vector<std::string>> ParseRacesIni(
        const std::string& a_text)
    {
        std::map<std::string, std::vector<std::string>> out;
        for (const auto& raw : Lines(a_text)) {
            const auto line = Trim(raw);
            if (line.empty() || line.front() == '#') {
                continue;
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const auto race = Trim(line.substr(0, eq));
            if (race.empty()) {
                continue;
            }
            // right side: comma-separated ini paths (ReadRaces:792-794)
            std::vector<std::string> paths;
            std::string              rest = line.substr(eq + 1);
            std::size_t              start = 0;
            while (start <= rest.size()) {
                const auto comma = rest.find(',', start);
                const auto token = Trim(rest.substr(start,
                    comma == std::string::npos ? std::string::npos : comma - start));
                if (!token.empty()) {
                    paths.push_back(token);
                }
                if (comma == std::string::npos) {
                    break;
                }
                start = comma + 1;
            }
            if (!paths.empty()) {
                auto& entry = out[race];
                entry.insert(entry.end(), paths.begin(), paths.end());
            }
        }
        return out;
    }

    SliderSets ParseSlidersIni(const std::string& a_text)
    {
        SliderSets out;
        // skee64 initializes gender = 0 (Male) before any section header
        // (ReadSliders:855), so pre-section lines land in Male.
        std::vector<std::string>* current = &out.male;
        for (const auto& raw : Lines(a_text)) {
            const auto line = Trim(raw);
            if (line.empty() || line.front() == '#') {
                continue;
            }
            if (line.front() == '[') {
                // Only Male/Female prefixes switch the section; any other
                // header leaves it unchanged (ReadSliders:867-875).
                const auto body = line.substr(1);
                if (StartsWithNoCase(body, "Male")) {
                    current = &out.male;
                } else if (StartsWithNoCase(body, "Female")) {
                    current = &out.female;
                }
                continue;
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const auto name = Trim(line.substr(0, eq));
            if (name.empty()) {
                continue;
            }
            // Fields after '=': CategoryFlag, Type, data... - only the
            // continuous "Slider" type is a morphs.custom value carrier.
            const auto rest  = line.substr(eq + 1);
            const auto comma = rest.find(',');
            if (comma == std::string::npos) {
                continue;
            }
            auto       typeEnd = rest.find(',', comma + 1);
            const auto type    = Trim(rest.substr(comma + 1,
                   typeEnd == std::string::npos ? std::string::npos
                                                : typeEnd - comma - 1));
            if (StartsWithNoCase(type, "Slider")) {
                current->push_back(name);
            }
        }
        std::sort(out.male.begin(), out.male.end());
        out.male.erase(std::unique(out.male.begin(), out.male.end()), out.male.end());
        std::sort(out.female.begin(), out.female.end());
        out.female.erase(std::unique(out.female.begin(), out.female.end()),
            out.female.end());
        return out;
    }

    SliderMorphSets ParseSliderMorphs(const std::string& a_text)
    {
        SliderMorphSets out;
        auto*           current = &out.male;  // gender defaults to Male, as above
        for (const auto& raw : Lines(a_text)) {
            const auto line = Trim(raw);
            if (line.empty() || line.front() == '#') {
                continue;
            }
            if (line.front() == '[') {
                const auto body = line.substr(1);
                if (StartsWithNoCase(body, "Male")) {
                    current = &out.male;
                } else if (StartsWithNoCase(body, "Female")) {
                    current = &out.female;
                }
                continue;
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const auto name = Trim(line.substr(0, eq));
            if (name.empty()) {
                continue;
            }
            std::vector<std::string> fields;
            const auto               rest = line.substr(eq + 1);
            std::size_t              start = 0;
            while (start <= rest.size()) {
                const auto comma = rest.find(',', start);
                fields.push_back(Trim(rest.substr(start,
                    comma == std::string::npos ? std::string::npos : comma - start)));
                if (comma == std::string::npos) {
                    break;
                }
                start = comma + 1;
            }
            // fields: CategoryFlag, Type, morph names...
            if (fields.size() < 3 || !StartsWithNoCase(fields[1], "Slider")) {
                continue;
            }
            auto& morphs = (*current)[name];
            for (std::size_t i = 2; i < fields.size(); ++i) {
                if (!fields[i].empty()) {
                    morphs.push_back(fields[i]);
                }
            }
        }
        return out;
    }

    void MergeSliderNames(std::vector<std::string>&       a_into,
                          const std::vector<std::string>& a_from)
    {
        a_into.insert(a_into.end(), a_from.begin(), a_from.end());
        std::sort(a_into.begin(), a_into.end());
        a_into.erase(std::unique(a_into.begin(), a_into.end()), a_into.end());
    }
}
