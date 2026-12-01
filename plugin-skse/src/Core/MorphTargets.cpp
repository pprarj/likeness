#include "MorphTargets.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <sstream>

namespace Likeness::MorphTargets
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

        std::string Lower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
            return a_text;
        }
    }

    std::string NormalizePath(const std::string& a_path)
    {
        std::string out = Lower(Trim(a_path));
        std::replace(out.begin(), out.end(), '/', '\\');
        while (!out.empty() && out.front() == '\\') {
            out.erase(out.begin());
        }
        constexpr std::string_view kMeshes = "meshes\\";
        if (out.compare(0, kMeshes.size(), kMeshes) == 0) {
            out.erase(0, kMeshes.size());
        }
        return out;
    }

    std::vector<ExtensionLine> ParseMorphsIni(const std::string& a_text)
    {
        std::vector<ExtensionLine> out;
        std::string                text = a_text;
        if (text.size() >= 3 && text[0] == '\xEF' && text[1] == '\xBB' &&
            text[2] == '\xBF') {
            text.erase(0, 3);
        }
        std::istringstream stream(text);
        std::string        raw;
        while (std::getline(stream, raw)) {
            const auto line = Trim(raw);
            if (line.empty() || line.front() == '#' || line.front() == ';') {
                continue;
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos || Lower(Trim(line.substr(0, eq))) != "extension") {
                continue;
            }
            // "extension = <host>, <extension>[, <extension>...]": the real
            // High Poly Head morphs.ini lists up to nine per host.
            std::vector<std::string> fields;
            const auto               rest  = line.substr(eq + 1);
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
            if (fields.size() < 2 || fields[0].empty()) {
                continue;
            }
            const auto host = NormalizePath(fields[0]);
            for (std::size_t i = 1; i < fields.size(); ++i) {
                if (!fields[i].empty()) {
                    out.push_back({ host, fields[i] });
                }
            }
        }
        return out;
    }

    Index BuildIndex(const std::vector<ExtensionLine>& a_lines,
                     const std::set<std::string>&      a_hosts,
                     const TriReader&                  a_hostReader,
                     const TriReader&                  a_extensionReader)
    {
        Index                                      out;
        std::map<std::string, std::optional<TriSummary>> extensionCache;
        for (const auto& host : a_hosts) {
            out.hosts[host].self = a_hostReader(host);
        }
        for (const auto& line : a_lines) {
            const auto found = out.hosts.find(line.host);
            if (found == out.hosts.end()) {
                continue;  // no installed head part uses this chargen tri
            }
            auto cached = extensionCache.find(line.extension);
            if (cached == extensionCache.end()) {
                cached = extensionCache.emplace(
                    line.extension, a_extensionReader(line.extension)).first;
            }
            if (!cached->second) {
                continue;  // unreadable extension: it settles nothing
            }
            auto& extensions = found->second.extensions;
            const bool known = std::any_of(extensions.begin(), extensions.end(),
                [&](const Extension& a_ext) { return a_ext.path == line.extension; });
            if (!known) {
                extensions.push_back({ line.extension, *cached->second });
            }
        }
        return out;
    }

    Evaluation Evaluate(const Index&                    a_index,
                        const std::vector<std::string>& a_hostPaths,
                        const std::vector<std::string>& a_morphs)
    {
        std::set<std::string> wanted;
        for (const auto& morph : a_morphs) {
            wanted.insert(Lower(morph));
        }
        const auto carries = [&](const TriSummary& a_tri) {
            return std::any_of(wanted.begin(), wanted.end(),
                [&](const std::string& a_name) { return a_tri.morphs.count(a_name) != 0; });
        };

        std::vector<std::string> mismatches;
        bool                     settled = false;
        for (const auto& path : a_hostPaths) {
            const auto found = a_index.hosts.find(NormalizePath(path));
            if (found == a_index.hosts.end()) {
                continue;
            }
            const auto& host = found->second;
            if (!host.self || host.self->vertexCount < 0) {
                continue;  // host unreadable: nothing here can be settled
            }
            if (carries(*host.self)) {
                return { Verdict::kMoves, {} };
            }
            for (const auto& ext : host.extensions) {
                if (!carries(ext.tri)) {
                    continue;
                }
                if (ext.tri.vertexCount == host.self->vertexCount) {
                    return { Verdict::kMoves, {} };
                }
                settled = true;
                mismatches.push_back(std::format("{} has {} vertices, {} has {}",
                    ext.path, ext.tri.vertexCount, found->first, host.self->vertexCount));
            }
        }
        if (!settled) {
            return { Verdict::kUnknown, {} };
        }
        std::string detail;
        for (const auto& item : mismatches) {
            detail += (detail.empty() ? "" : "; ") + item;
        }
        return { Verdict::kDropped, std::move(detail) };
    }
}
