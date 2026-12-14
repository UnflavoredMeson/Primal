// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EnginePacking.h"

#include "Content/ContentToEngine.h"
#include "TextureImporter.h"

#include <bit>
#include <cassert>
#include <limits>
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

auto overwrite_u32(std::vector<u8> &buffer, const size_t offset, const u32 value) -> void
{
    assert(offset + sizeof(u32) <= buffer.size());
    for (u32 byte{}; byte < sizeof(u32); ++byte)
    {
        buffer[offset + byte] = static_cast<u8>((value >> (byte * 8)) & 0xff);
    }
}

auto append_block(std::vector<u8> &buffer, const std::span<const u8> data) -> void
{
    buffer.insert(buffer.end(), data.begin(), data.end());
    while (buffer.size() % 4 != 0)
    {
        buffer.push_back(0);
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

auto effective_lod_id(const Mesh &mesh) -> u32
{
    return mesh.lod_id == u32_invalid_id ? 0 : mesh.lod_id;
}

}

auto pack_geometry_for_engine(const LodGroup &lod_group) -> std::vector<u8>
{
    u32 lod_count{1};
    for (const Mesh &mesh : lod_group.meshes)
    {
        const u32 lod_id{effective_lod_id(mesh)};
        assert(lod_id < std::numeric_limits<u32>::max() - 1);
        lod_count = lod_id + 1 > lod_count ? lod_id + 1 : lod_count;
    }

    std::vector<std::vector<const Mesh *>> lod_meshes(lod_count);
    std::vector<f32> thresholds(lod_count, -1.f);
    std::vector<bool> has_threshold(lod_count, false);
    for (const Mesh &mesh : lod_group.meshes)
    {
        const u32 lod_id{effective_lod_id(mesh)};
        lod_meshes[lod_id].push_back(&mesh);
        if (!has_threshold[lod_id])
        {
            thresholds[lod_id] = mesh.lod_threshold;
            has_threshold[lod_id] = true;
        }
        else
        {
            assert(thresholds[lod_id] == mesh.lod_threshold);
        }
    }

    std::vector<u8> buffer;
    append_u32(buffer, lod_count);
    for (const f32 threshold : thresholds)
    {
        append_u32(buffer, std::bit_cast<u32>(threshold));
    }
    for (const std::vector<const Mesh *> &lod : lod_meshes)
    {
        assert(lod.size() <= std::numeric_limits<u32>::max());
        append_u32(buffer, static_cast<u32>(lod.size()));
    }

    const size_t size_of_submeshes_offset{buffer.size()};
    append_u32(buffer, 0);
    const size_t submeshes_begin{buffer.size()};
    for (const std::vector<const Mesh *> &lod : lod_meshes)
    {
        for (const Mesh *const mesh : lod)
        {
            const u32 vertex_count{static_cast<u32>(mesh->vertices.size())};
            assert(mesh->position_buffer.size() == static_cast<size_t>(vertex_count) * sizeof(math::v3));
            assert(vertex_count == 0 || mesh->element_buffer.size() % vertex_count == 0);
            append_block(buffer, std::span<const u8>{mesh->position_buffer.data(), mesh->position_buffer.size()});
            append_block(buffer, std::span<const u8>{mesh->element_buffer.data(), mesh->element_buffer.size()});

            if (vertex_count < 65536)
            {
                for (const u32 index : mesh->indices)
                {
                    assert(index < vertex_count);
                    const u16 index_u16{static_cast<u16>(index)};
                    buffer.push_back(static_cast<u8>(index_u16 & 0xff));
                    buffer.push_back(static_cast<u8>((index_u16 >> 8) & 0xff));
                }
            }
            else
            {
                for (const u32 index : mesh->indices)
                {
                    append_u32(buffer, index);
                }
            }
            while (buffer.size() % 4 != 0)
            {
                buffer.push_back(0);
            }
        }
    }

    const size_t submeshes_size{buffer.size() - submeshes_begin};
    assert(submeshes_size <= std::numeric_limits<u32>::max());
    overwrite_u32(buffer, size_of_submeshes_offset, static_cast<u32>(submeshes_size));

    for (const std::vector<const Mesh *> &lod : lod_meshes)
    {
        for (const Mesh *const mesh : lod)
        {
            const u32 vertex_count{static_cast<u32>(mesh->vertices.size())};
            const u32 index_count{static_cast<u32>(mesh->indices.size())};
            const u32 elements_size{
                vertex_count == 0 ? 0 : static_cast<u32>(mesh->element_buffer.size() / vertex_count)};
            append_u32(buffer, elements_size);
            append_u32(buffer, vertex_count);
            append_u32(buffer, index_count);
            append_u32(buffer, std::to_underlying(mesh->elements_type));
            append_u32(buffer, 4);
        }
    }

    return buffer;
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
