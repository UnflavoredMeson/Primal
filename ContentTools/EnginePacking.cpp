// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EnginePacking.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace primal::tools
{
namespace
{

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

auto packed_submesh_count(const std::span<const u8> geometry) -> u32
{
    const auto read{
        [&](const u64 index) -> u64
        {
            u32 value{0};
            std::memcpy(&value, geometry.data() + index * sizeof(u32), sizeof(u32));
            return value;
        }};
    // The number of LODs, a threshold for each, a number of submeshes for each, and the size of the submeshes.
    const u64 word_count{geometry.size() / sizeof(u32)};
    const u64 lod_count{word_count != 0 ? read(0) : 0};
    if (lod_count == 0 || 2 + 2 * lod_count > word_count)
    {
        return 0;
    }
    u64 submesh_count{0};
    for (u64 lod{0}; lod < lod_count; ++lod)
    {
        submesh_count += read(1 + lod_count + lod);
    }
    // After them, five numbers about each.
    const u64 size{(2 + 2 * lod_count) * sizeof(u32) + read(1 + 2 * lod_count) + submesh_count * 5 * sizeof(u32)};
    return size == geometry.size() ? static_cast<u32>(submesh_count) : 0;
}

}
