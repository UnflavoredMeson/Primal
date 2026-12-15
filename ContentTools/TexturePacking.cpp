// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Content/ContentToEngine.h"
#include "EnginePacking.h"
#include "TextureImporter.h"

#include <algorithm>
#include <cassert>
#include <span>
#include <vector>

namespace primal::tools
{
namespace
{

struct TextureSubresource
{
    u32 width;
    u32 height;
    u32 row_pitch;
    u32 slice_pitch;
    std::span<const u8> bytes;
};

auto append_u32(std::vector<u8> &buffer, const u32 value) -> void
{
    for (u32 shift{}; shift < 32; shift += 8)
    {
        buffer.push_back(static_cast<u8>((value >> shift) & 0xff));
    }
}

[[nodiscard]] auto read_texture_subresources(const TextureData &data) -> std::vector<TextureSubresource>
{
    std::vector<TextureSubresource> subresources;
    size_t offset{};
    while (offset < data.subresource_data.size())
    {
        assert(data.subresource_data.size() - offset >= sizeof(u32) * 4);
        const auto read_u32 = [&data, &offset]
        {
            const std::vector<u8> &bytes{data.subresource_data};
            const u32 value{
                static_cast<u32>(bytes[offset]) | (static_cast<u32>(bytes[offset + 1]) << 8) |
                (static_cast<u32>(bytes[offset + 2]) << 16) | (static_cast<u32>(bytes[offset + 3]) << 24)};
            offset += sizeof(u32);
            return value;
        };
        const u32 width{read_u32()};
        const u32 height{read_u32()};
        const u32 row_pitch{read_u32()};
        const u32 slice_pitch{read_u32()};
        assert(slice_pitch <= data.subresource_data.size() - offset);
        subresources.push_back(
            {.width = width,
             .height = height,
             .row_pitch = row_pitch,
             .slice_pitch = slice_pitch,
             .bytes = std::span<const u8>{data.subresource_data}.subspan(offset, slice_pitch)});
        offset += slice_pitch;
    }
    return subresources;
}

}

auto pack_texture_for_engine(const TextureData &data) -> std::vector<u8>
{
    const TextureInfo &info{data.info};
    const std::vector<TextureSubresource> subresources{read_texture_subresources(data)};
    assert(info.width != 0 && info.height != 0 && info.array_size != 0 && info.mip_levels != 0);

    std::vector<u8> buffer;
    append_u32(buffer, info.width);
    append_u32(buffer, info.height);
    append_u32(buffer, info.array_size);
    append_u32(buffer, info.flags);
    append_u32(buffer, info.mip_levels);
    append_u32(buffer, info.format);

    const bool is_volume{(info.flags & content::TextureFlags::is_volume_map) != 0};
    if (is_volume)
    {
        size_t subresource_index{};
        u32 depth{info.array_size};
        for (u32 mip{}; mip < info.mip_levels; ++mip)
        {
            assert(subresource_index < subresources.size());
            const TextureSubresource &first{subresources[subresource_index]};
            append_u32(buffer, first.row_pitch);
            append_u32(buffer, first.slice_pitch);
            for (u32 z{}; z < depth; ++z)
            {
                assert(subresource_index < subresources.size());
                const TextureSubresource &subresource{subresources[subresource_index++]};
                assert(subresource.slice_pitch == first.slice_pitch);
                buffer.insert(buffer.end(), subresource.bytes.begin(), subresource.bytes.end());
            }
            depth = std::max(depth >> 1, 1u);
        }
        assert(subresource_index == subresources.size());
        return buffer;
    }

    assert(subresources.size() == static_cast<size_t>(info.array_size) * info.mip_levels);
    for (u32 slice{}; slice < info.array_size; ++slice)
    {
        for (u32 mip{}; mip < info.mip_levels; ++mip)
        {
            const TextureSubresource &subresource{subresources[static_cast<size_t>(slice) * info.mip_levels + mip]};
            append_u32(buffer, subresource.row_pitch);
            append_u32(buffer, subresource.slice_pitch);
            buffer.insert(buffer.end(), subresource.bytes.begin(), subresource.bytes.end());
        }
    }
    return buffer;
}

}
