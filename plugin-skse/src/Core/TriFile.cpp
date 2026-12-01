#include "TriFile.h"

#include <cstring>

namespace Likeness::TriFile
{
    namespace
    {
        std::int32_t ReadI32(const std::uint8_t* a_data, std::size_t a_offset)
        {
            std::int32_t value = 0;
            std::memcpy(&value, a_data + a_offset, sizeof(value));
            return value;
        }

        // A name longer than this is treated as a corrupt record, not a name.
        constexpr std::int32_t kMaxNameLength = 256;
    }

    std::optional<Header> ParseHeader(const std::uint8_t* a_data, std::size_t a_size)
    {
        if (!a_data || a_size < kHeaderSize ||
            std::memcmp(a_data, "FRTRI003", 8) != 0) {
            return std::nullopt;
        }
        Header header;
        header.vertexCount         = ReadI32(a_data, 8);
        header.triangleCount       = ReadI32(a_data, 12);
        header.quadCount           = ReadI32(a_data, 16);
        header.uvCount             = ReadI32(a_data, 28);
        header.flags               = ReadI32(a_data, 32);
        header.morphCount          = ReadI32(a_data, 36);
        header.modifierCount       = ReadI32(a_data, 40);
        header.modifierVertexCount = ReadI32(a_data, 44);
        if (header.vertexCount < 0 || header.triangleCount < 0 ||
            header.quadCount < 0 || header.uvCount < 0 ||
            header.morphCount < 0 || header.modifierCount < 0 ||
            header.modifierVertexCount < 0) {
            return std::nullopt;
        }
        return header;
    }

    std::uint64_t MorphSectionOffset(const Header& a_header)
    {
        const auto vertices  = static_cast<std::uint64_t>(a_header.vertexCount);
        const auto triangles = static_cast<std::uint64_t>(a_header.triangleCount);
        const auto quads     = static_cast<std::uint64_t>(a_header.quadCount);
        std::uint64_t offset = kHeaderSize + vertices * 12 + triangles * 12 + quads * 16;
        if ((a_header.flags & 1) != 0) {
            offset += static_cast<std::uint64_t>(a_header.uvCount) * 8 +
                      triangles * 12 + quads * 16;
        }
        return offset;
    }

    std::optional<Info> Parse(const std::uint8_t* a_data, std::size_t a_size)
    {
        const auto header = ParseHeader(a_data, a_size);
        if (!header) {
            return std::nullopt;
        }
        Info info;
        info.header = *header;
        info.morphNames.reserve(static_cast<std::size_t>(header->morphCount));

        std::uint64_t offset = MorphSectionOffset(*header);
        // Per record after the name: float32 scale + int16 x 3 per vertex.
        const std::uint64_t payload =
            4 + static_cast<std::uint64_t>(header->vertexCount) * 6;
        for (std::int32_t i = 0; i < header->morphCount; ++i) {
            if (offset + 4 > a_size) {
                return std::nullopt;
            }
            const auto length = ReadI32(a_data, static_cast<std::size_t>(offset));
            if (length <= 0 || length > kMaxNameLength) {
                return std::nullopt;
            }
            offset += 4;
            if (offset + static_cast<std::uint64_t>(length) + payload > a_size) {
                return std::nullopt;
            }
            std::string name(reinterpret_cast<const char*>(a_data + offset),
                static_cast<std::size_t>(length));
            while (!name.empty() && name.back() == '\0') {
                name.pop_back();
            }
            info.morphNames.push_back(std::move(name));
            offset += static_cast<std::uint64_t>(length) + payload;
        }
        return info;
    }
}
