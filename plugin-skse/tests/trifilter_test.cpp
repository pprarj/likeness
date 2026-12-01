// Offline tests for Core/TriFile and Core/MorphTargets (the extended-slider
// .tri filter). Synthetic cases always run. The cases that read real .tri
// files use third-party fixtures under tests/fixtures/tri/ (not in this
// repository); they SKIP with a message when the folder is absent.
//
// Working directory must be plugin-skse/ (fixtures resolve relative to it).

#include "Core/MorphTargets.h"
#include "Core/SliderCatalog.h"
#include "Core/TriFile.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using namespace Likeness;
    namespace fs = std::filesystem;

    int g_failures = 0;
    int g_skipped  = 0;

    void Check(bool a_ok, const std::string& a_what)
    {
        if (!a_ok) {
            ++g_failures;
            std::cout << "FAIL: " << a_what << "\n";
        }
    }

    // Builds a minimal valid .tri: header, vertices, no faces, no UVs, then
    // the named morphs (all-zero deltas).
    std::vector<std::uint8_t> MakeTri(std::int32_t a_vertices,
                                      const std::vector<std::string>& a_morphs)
    {
        std::vector<std::uint8_t> out(TriFile::kHeaderSize, 0);
        std::memcpy(out.data(), "FRTRI003", 8);
        const std::int32_t morphCount = static_cast<std::int32_t>(a_morphs.size());
        std::memcpy(out.data() + 8, &a_vertices, 4);
        std::memcpy(out.data() + 36, &morphCount, 4);
        out.resize(out.size() + static_cast<std::size_t>(a_vertices) * 12, 0);
        for (const auto& name : a_morphs) {
            const std::int32_t length = static_cast<std::int32_t>(name.size()) + 1;
            const auto         at     = out.size();
            out.resize(at + 4 + static_cast<std::size_t>(length) + 4 +
                       static_cast<std::size_t>(a_vertices) * 6, 0);
            std::memcpy(out.data() + at, &length, 4);
            std::memcpy(out.data() + at + 4, name.data(), name.size());
        }
        return out;
    }

    std::optional<std::vector<std::uint8_t>> ReadFile(const fs::path& a_path)
    {
        std::ifstream in(a_path, std::ios::binary);
        if (!in) {
            return std::nullopt;
        }
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), {});
    }

    std::optional<std::string> ReadText(const fs::path& a_path)
    {
        const auto bytes = ReadFile(a_path);
        if (!bytes) {
            return std::nullopt;
        }
        return std::string(bytes->begin(), bytes->end());
    }

    MorphTargets::TriReader ReaderOver(std::vector<fs::path> a_roots, const std::string& a_prefix)
    {
        return [a_roots, a_prefix](const std::string& a_path) -> std::optional<MorphTargets::TriSummary> {
            for (const auto& root : a_roots) {
                const auto bytes = ReadFile(root / a_prefix / a_path);
                if (!bytes) {
                    continue;
                }
                const auto info = TriFile::Parse(bytes->data(), bytes->size());
                if (!info) {
                    return std::nullopt;
                }
                MorphTargets::TriSummary out;
                out.vertexCount = info->header.vertexCount;
                for (auto name : info->morphNames) {
                    for (auto& c : name) {
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    }
                    out.morphs.insert(name);
                }
                return out;
            }
            return std::nullopt;
        };
    }

    void TestSynthetic()
    {
        const auto tri = MakeTri(10, { "Alpha", "Beta" });
        const auto header = TriFile::ParseHeader(tri.data(), tri.size());
        Check(header && header->vertexCount == 10 && header->morphCount == 2, "synthetic header");
        const auto info = TriFile::Parse(tri.data(), tri.size());
        Check(info && info->morphNames == std::vector<std::string>{ "Alpha", "Beta" },
            "synthetic morph names");

        auto bad = tri;
        bad[0] = 'X';
        Check(!TriFile::ParseHeader(bad.data(), bad.size()), "bad signature rejected");
        Check(!TriFile::ParseHeader(tri.data(), 20), "short buffer rejected");
        Check(!TriFile::Parse(tri.data(), tri.size() - 1), "truncated morph record rejected");

        Check(MorphTargets::NormalizePath("Meshes/KL\\High Poly Head/X.tri") ==
              "kl\\high poly head\\x.tri", "NormalizePath");

        const auto lines = MorphTargets::ParseMorphsIni(
            "#Female\nextension = A\\Host.tri, E\\one.tri, E\\two.tri\nother = 1\nextension = nocomma\n");
        Check(lines.size() == 2 && lines[0].host == "a\\host.tri" &&
              lines[1].extension == "E\\two.tri", "ParseMorphsIni, several extensions per host");

        const auto morphs = SliderCatalog::ParseSliderMorphs(
            "[Female]\nS_Width = 128, Slider, M_Narrow, M_Wide\nP = 1, Preset, X\n");
        Check(morphs.female.size() == 1 &&
              morphs.female.at("S_Width") == std::vector<std::string>{ "M_Narrow", "M_Wide" },
            "ParseSliderMorphs");

        // Index: host H (100 vertices), extension that fits, extension that does not.
        const std::vector<MorphTargets::ExtensionLine> ext = {
            { "h.tri", "fit.tri" }, { "h.tri", "wrong.tri" }, { "other.tri", "wrong.tri" } };
        const auto hostReader = [](const std::string&) {
            MorphTargets::TriSummary s;
            s.vertexCount = 100;
            s.morphs      = { "vanilla_morph" };
            return std::optional<MorphTargets::TriSummary>(s);
        };
        const auto extReader = [](const std::string& a_path) {
            MorphTargets::TriSummary s;
            if (a_path == "fit.tri") {
                s.vertexCount = 100;
                s.morphs      = { "fit_morph" };
            } else {
                s.vertexCount = 200;
                s.morphs      = { "wrong_morph" };
            }
            return std::optional<MorphTargets::TriSummary>(s);
        };
        const auto index = MorphTargets::BuildIndex(ext, { "h.tri" }, hostReader, extReader);
        using V = MorphTargets::Verdict;
        Check(MorphTargets::Evaluate(index, { "H.tri" }, { "FIT_Morph" }).verdict == V::kMoves,
            "fitting extension moves (case-insensitive)");
        const auto dropped = MorphTargets::Evaluate(index, { "h.tri" }, { "wrong_morph" });
        Check(dropped.verdict == V::kDropped && dropped.detail.find("200") != std::string::npos,
            "mismatching extension is dropped, detail has the counts");
        Check(MorphTargets::Evaluate(index, { "h.tri" }, { "vanilla_morph" }).verdict == V::kMoves,
            "morph in the host tri itself moves");
        Check(MorphTargets::Evaluate(index, { "h.tri" }, { "nobody_has_this" }).verdict == V::kUnknown,
            "morph in no known tri is Unknown (kept)");
        Check(MorphTargets::Evaluate(index, { "unlisted.tri" }, { "wrong_morph" }).verdict == V::kUnknown,
            "host not in the index is Unknown (kept)");
        Check(MorphTargets::Evaluate(index, { "unlisted.tri", "h.tri" }, { "fit_morph" }).verdict == V::kMoves,
            "any chosen host that takes the morph wins");
        const auto unreadable = MorphTargets::BuildIndex(ext, { "h.tri" },
            [](const std::string&) { return std::optional<MorphTargets::TriSummary>{}; }, extReader);
        Check(MorphTargets::Evaluate(unreadable, { "h.tri" }, { "wrong_morph" }).verdict == V::kUnknown,
            "unreadable host never drops");
    }

    void TestReal()
    {
        const fs::path root = "tests/fixtures/tri";
        if (!fs::exists(root)) {
            ++g_skipped;
            std::cout << "SKIP: tests/fixtures/tri absent (third-party .tri files are not shipped; this case runs only when they are placed there)\n";
            return;
        }

        // 1. every real file walks cleanly: morph records end where the file ends
        int walked = 0;
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".tri") {
                continue;
            }
            const auto bytes = ReadFile(entry.path());
            const auto info  = bytes ? TriFile::Parse(bytes->data(), bytes->size()) : std::nullopt;
            Check(info && static_cast<std::int32_t>(info->morphNames.size()) == info->header.morphCount,
                "real tri parses: " + entry.path().string());
            ++walked;
        }
        Check(walked >= 8, "found the real tri fixtures");

        // 2. the two vertex counts the project notes name
        const auto vanilla = ReaderOver({ root / "vanilla" }, "");
        const auto hph     = ReaderOver({ root / "hph" }, "");
        const auto vHead   = vanilla("actors\\character\\character assets\\femaleheadchargen.tri");
        const auto hHead   = hph("kl\\high poly head\\femaleheadchargen.tri");
        Check(vHead && vHead->vertexCount == 996, "vanilla female head chargen has 996 vertices");
        Check(hHead && hHead->vertexCount == 3832, "HPH female head chargen has 3832 vertices");

        // 3. real chain: morphs.ini -> extension tri -> vertex count -> verdict
        const auto efmIni = ReadText(root / "efm/actors/character/facegenmorphs/Expressive Facegen Morphs.esl/morphs.ini");
        const auto hphIni = ReadText(root / "hph/actors/character/facegenmorphs/high poly head.esm/morphs.ini");
        const auto sliders = ReadText(root / "efm/actors/character/facegenmorphs/Expressive Facegen Morphs.esl/sliders/human.ini");
        if (!efmIni || !hphIni || !sliders) {
            Check(false, "real morphs.ini / slider ini readable");
            return;
        }
        auto lines = MorphTargets::ParseMorphsIni(*efmIni);
        const auto hphLines = MorphTargets::ParseMorphsIni(*hphIni);
        lines.insert(lines.end(), hphLines.begin(), hphLines.end());

        const std::string vanillaHost = "actors\\character\\character assets\\femaleheadchargen.tri";
        const std::string hphHost     = "kl\\high poly head\\femaleheadchargen.tri";
        const auto hostReader = [&](const std::string& a_path) {
            auto r = vanilla(a_path);
            return r ? r : hph(a_path);
        };
        const auto extReader = ReaderOver({ root / "efm/actors/character/facegenmorphs/morphs",
                                            root / "hph/actors/character/facegenmorphs/morphs" }, "");
        const auto index = MorphTargets::BuildIndex(lines, { vanillaHost, hphHost }, hostReader, extReader);

        const auto morphs = SliderCatalog::ParseSliderMorphs(*sliders).female;
        const auto lip    = morphs.find("EFM_Lip_Width");
        Check(lip != morphs.end(), "EFM_Lip_Width is a real female slider");
        if (lip == morphs.end()) {
            return;
        }
        using V = MorphTargets::Verdict;
        Check(MorphTargets::Evaluate(index, { vanillaHost }, lip->second).verdict == V::kMoves,
            "EFM slider moves on the vanilla head (996 = 996)");
        Check(MorphTargets::Evaluate(index, { hphHost }, lip->second).verdict == V::kMoves,
            "EFM slider moves on the HPH head through the HPH-specific extension (3832 = 3832)");

        // The hypothetical the filter exists for: the 996-vertex EFM extension
        // attached to the 3832-vertex head, with nothing else carrying the morph.
        const std::vector<MorphTargets::ExtensionLine> only = { { hphHost, "EFM\\Female\\FemaleHead.tri" } };
        const auto lone = MorphTargets::BuildIndex(only, { hphHost }, hostReader, extReader);
        const auto verdict = MorphTargets::Evaluate(lone, { hphHost }, lip->second);
        Check(verdict.verdict == V::kDropped, "996-vertex EFM extension on the 3832-vertex head is dropped");
        Check(verdict.detail.find("996") != std::string::npos && verdict.detail.find("3832") != std::string::npos,
            "the drop detail names both counts");
    }
}

int main()
{
    TestSynthetic();
    TestReal();
    std::cout << (g_failures == 0 ? "OK" : "FAILED") << " (" << g_failures
              << " failures, " << g_skipped << " skipped)\n";
    return g_failures == 0 ? 0 : 1;
}
