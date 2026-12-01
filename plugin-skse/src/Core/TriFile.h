#pragma once

// Pure-logic reader for FaceGen .tri files (the chargen morph targets RaceMenu
// and skee64 apply to a head part's mesh). Only what the extended-slider
// filter needs: the signature, the vertex count and the morph names.
//
// Layout (checked against the .tri files of the installed Expressive Facegen
// Morphs: every file walks to exactly its size):
//
//   0   char[8]  "FRTRI003"
//   8   int32    vertex count
//   12  int32    triangle count
//   16  int32    quad count
//   20  int32    unknown (0 in every file seen)
//   24  int32    unknown (0 in every file seen)
//   28  int32    UV count
//   32  int32    flags (bit 0 = UV data present)
//   36  int32    morph count
//   40  int32    modifier count
//   44  int32    modifier vertex count
//   48  16 bytes (reserved / unknown)
//   64  vertices (3 x float32), triangles (3 x int32), quads (4 x int32),
//       then when flags & 1: UVs (2 x float32), UV triangles, UV quads
//   ..  morph records: int32 name length (counts the trailing NUL), name,
//       float32 scale, int16 x 3 x vertex count
//
// The morph-name walk is validated offline, not against the engine: the skee64
// source is not on this machine.
//
// No engine includes: compiled into the offline test harness as well.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Likeness::TriFile
{
    inline constexpr std::size_t kHeaderSize = 64;

    struct Header
    {
        std::int32_t vertexCount{ 0 };
        std::int32_t triangleCount{ 0 };
        std::int32_t quadCount{ 0 };
        std::int32_t uvCount{ 0 };
        std::int32_t flags{ 0 };
        std::int32_t morphCount{ 0 };
        std::int32_t modifierCount{ 0 };
        std::int32_t modifierVertexCount{ 0 };
    };

    struct Info
    {
        Header                   header;
        std::vector<std::string> morphNames;  // file order, NUL stripped
    };

    // Signature + counts only. nullopt when the buffer is shorter than the
    // header, the signature is not "FRTRI003", or a count is negative.
    [[nodiscard]] std::optional<Header> ParseHeader(const std::uint8_t* a_data,
                                                    std::size_t         a_size);

    // Header plus the morph names. nullopt on a bad header or when a record
    // runs past the buffer; pass the whole file.
    [[nodiscard]] std::optional<Info> Parse(const std::uint8_t* a_data,
                                            std::size_t         a_size);

    // Byte offset of the first morph record for a given header.
    [[nodiscard]] std::uint64_t MorphSectionOffset(const Header& a_header);
}
