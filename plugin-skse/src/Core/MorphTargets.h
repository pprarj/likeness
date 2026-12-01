#pragma once

// Pure-logic model of "which extended slider moves anything on the head parts
// the preset picked". A RaceMenu extended slider names morphs; the morphs live
// in extension .tri files that morphs.ini attaches to a head part's chargen
// .tri ("extension = <chargen tri>, <extension tri>"). An extension whose
// vertex count differs from the chargen mesh cannot be applied to it, so a
// slider that only reaches such extensions moves nothing.
//
// ASSUMPTION (VERIFY V024): skee64 skips, silently, an extension .tri whose
// vertex count differs from the mesh. Support: the FaceGen 0.23.0 release
// notes describe the same filter, and the facegen morphs shipped for the
// vanilla head (996 vertices) and the High Poly Head (3832) cannot both apply
// to one mesh. The skee64 source that would settle it is not on this machine.
//
// The filter is deliberately conservative: it DROPS a slider only when every
// extension that carries one of its morphs is known to mismatch every chosen
// host. When the data does not settle the question (no morphs.ini entry, a
// .tri that could not be read) the slider is kept: Unknown, never Dropped.
//
// No engine includes: compiled into the offline test harness as well.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace Likeness::MorphTargets
{
    // Lowercase, '\\' separators, no leading "meshes\\" and no leading
    // separator: the key under which a .tri path is compared.
    [[nodiscard]] std::string NormalizePath(const std::string& a_path);

    struct ExtensionLine
    {
        std::string host;       // normalized chargen .tri path
        std::string extension;  // extension path as written, relative to the morphs root
    };

    // Reads the "extension = <host>, <extension>" lines of a morphs.ini; any
    // other line ('#' comments, headers, other keys) is skipped.
    [[nodiscard]] std::vector<ExtensionLine> ParseMorphsIni(const std::string& a_text);

    struct TriSummary
    {
        std::int32_t          vertexCount{ -1 };
        std::set<std::string> morphs;  // lowercase
    };

    // a_path is the NORMALIZED path of a host chargen tri, or the extension
    // path as written. nullopt = unreadable (absent, truncated, not a .tri).
    using TriReader = std::function<std::optional<TriSummary>(const std::string& a_path)>;

    struct Extension
    {
        std::string path;
        TriSummary  tri;
    };

    struct Host
    {
        std::optional<TriSummary> self;  // the chargen tri itself
        std::vector<Extension>    extensions;
    };

    struct Index
    {
        std::map<std::string, Host> hosts;  // key = normalized host path
    };

    // Builds the index for a_hosts (normalized chargen tri paths of the head
    // parts that exist): reads each host once, and each extension the lines
    // attach to it once. a_hostReader reads a host by normalized path,
    // a_extensionReader reads an extension by the path as written.
    [[nodiscard]] Index BuildIndex(const std::vector<ExtensionLine>& a_lines,
                                   const std::set<std::string>&      a_hosts,
                                   const TriReader&                  a_hostReader,
                                   const TriReader&                  a_extensionReader);

    enum class Verdict
    {
        kMoves,    // some chosen host takes one of the slider's morphs
        kDropped,  // the slider's morphs are only in extensions that mismatch
        kUnknown   // the data does not settle it: keep the slider
    };

    struct Evaluation
    {
        Verdict     verdict{ Verdict::kUnknown };
        std::string detail;  // for the log; filled on kDropped
    };

    // a_hostPaths: chargen tri paths of the head parts the preset chose (any
    // form; normalized here). a_morphs: the slider's morph names.
    [[nodiscard]] Evaluation Evaluate(const Index&                    a_index,
                                      const std::vector<std::string>& a_hostPaths,
                                      const std::vector<std::string>& a_morphs);
}
