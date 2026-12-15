// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"
#include "Content/ContentToEngine.h"

#include <bit>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace test::engine_format
{

struct Submesh
{
    u32 elements_size;
    u32 vertex_count;
    u32 index_count;
    u32 elements_type;
    u32 primitive_topology;
    u32 index_size;
    std::span<const u8> positions;
    std::span<const u8> elements;
    std::span<const u8> indices;
};

struct Geometry
{
    std::vector<f32> thresholds;
    std::vector<std::vector<Submesh>> lods;
};

struct TextureMip
{
    u32 row_pitch;
    u32 slice_pitch;
    std::span<const u8> bytes;
};

struct Texture
{
    u32 width;
    u32 height;
    u32 array_size;
    u32 flags;
    u32 mip_levels;
    u32 format;
    std::vector<std::vector<TextureMip>> slices;
};

namespace detail
{

struct Metadata
{
    u32 elements_size;
    u32 vertex_count;
    u32 index_count;
    u32 elements_type;
    u32 primitive_topology;
    u32 index_size;
};

[[nodiscard]] inline auto read_u32(const std::span<const u8> blob, size_t &offset) -> std::optional<u32>
{
    if (offset > blob.size() || blob.size() - offset < sizeof(u32))
    {
        return std::nullopt;
    }

    const u32 value{
        static_cast<u32>(blob[offset]) | (static_cast<u32>(blob[offset + 1]) << 8) |
        (static_cast<u32>(blob[offset + 2]) << 16) | (static_cast<u32>(blob[offset + 3]) << 24)};
    offset += sizeof(u32);
    return value;
}

[[nodiscard]] inline auto padded_size(const size_t size) -> std::optional<size_t>
{
    if (size > std::numeric_limits<size_t>::max() - 3)
    {
        return std::nullopt;
    }
    return (size + 3) & ~size_t{3};
}

[[nodiscard]] inline auto checked_multiply(const size_t lhs, const size_t rhs) -> std::optional<size_t>
{
    if (rhs != 0 && lhs > std::numeric_limits<size_t>::max() / rhs)
    {
        return std::nullopt;
    }
    return lhs * rhs;
}

[[nodiscard]] inline auto checked_add(const size_t lhs, const size_t rhs) -> std::optional<size_t>
{
    if (lhs > std::numeric_limits<size_t>::max() - rhs)
    {
        return std::nullopt;
    }
    return lhs + rhs;
}

}

[[nodiscard]] inline auto read_geometry(const std::span<const u8> blob) -> std::optional<Geometry>
{
    size_t offset{};
    const std::optional<u32> lod_count_value{detail::read_u32(blob, offset)};
    if (!lod_count_value)
    {
        return std::nullopt;
    }

    const size_t lod_count{*lod_count_value};
    if (lod_count > (blob.size() - offset) / (sizeof(u32) * 2))
    {
        return std::nullopt;
    }

    Geometry geometry{};
    geometry.thresholds.reserve(lod_count);
    geometry.lods.resize(lod_count);
    for (size_t i{}; i < lod_count; ++i)
    {
        const std::optional<u32> value{detail::read_u32(blob, offset)};
        if (!value)
        {
            return std::nullopt;
        }
        geometry.thresholds.push_back(std::bit_cast<f32>(*value));
    }

    std::vector<u32> submesh_counts;
    submesh_counts.reserve(lod_count);
    size_t total_submesh_count{};
    for (size_t i{}; i < lod_count; ++i)
    {
        const std::optional<u32> count{detail::read_u32(blob, offset)};
        if (!count || static_cast<size_t>(*count) > std::numeric_limits<size_t>::max() - total_submesh_count)
        {
            return std::nullopt;
        }
        total_submesh_count += *count;
        submesh_counts.push_back(*count);
    }

    const std::optional<u32> size_of_submeshes_value{detail::read_u32(blob, offset)};
    if (!size_of_submeshes_value || *size_of_submeshes_value > blob.size() - offset)
    {
        return std::nullopt;
    }
    const size_t data_size{*size_of_submeshes_value};
    const size_t metadata_offset{offset + data_size};
    offset = metadata_offset;
    constexpr size_t metadata_size{sizeof(u32) * 5};
    if (total_submesh_count > (blob.size() - metadata_offset) / metadata_size ||
        total_submesh_count * metadata_size != blob.size() - metadata_offset)
    {
        return std::nullopt;
    }

    std::vector<detail::Metadata> metadata;
    metadata.reserve(total_submesh_count);
    size_t expected_data_size{};
    for (size_t i{}; i < total_submesh_count; ++i)
    {
        const std::optional<u32> elements_size{detail::read_u32(blob, offset)};
        const std::optional<u32> vertex_count{detail::read_u32(blob, offset)};
        const std::optional<u32> index_count{detail::read_u32(blob, offset)};
        const std::optional<u32> elements_type{detail::read_u32(blob, offset)};
        const std::optional<u32> primitive_topology{detail::read_u32(blob, offset)};
        if (!elements_size || !vertex_count || !index_count || !elements_type || !primitive_topology)
        {
            return std::nullopt;
        }

        const u32 index_size{*vertex_count < 65536 ? 2u : 4u};
        const std::optional<size_t> positions_size{detail::checked_multiply(*vertex_count, sizeof(f32) * 3)};
        const std::optional<size_t> elements_data_size{detail::checked_multiply(*elements_size, *vertex_count)};
        const std::optional<size_t> indices_size{detail::checked_multiply(*index_count, index_size)};
        if (!positions_size || !elements_data_size || !indices_size)
        {
            return std::nullopt;
        }

        const std::optional<size_t> padded_positions{detail::padded_size(*positions_size)};
        const std::optional<size_t> padded_elements{detail::padded_size(*elements_data_size)};
        const std::optional<size_t> padded_indices{detail::padded_size(*indices_size)};
        if (!padded_positions || !padded_elements || !padded_indices)
        {
            return std::nullopt;
        }
        const std::optional<size_t> positions_and_elements{detail::checked_add(*padded_positions, *padded_elements)};
        if (!positions_and_elements)
        {
            return std::nullopt;
        }
        const std::optional<size_t> mesh_data_size{detail::checked_add(*positions_and_elements, *padded_indices)};
        if (!mesh_data_size)
        {
            return std::nullopt;
        }
        const std::optional<size_t> new_total{detail::checked_add(expected_data_size, *mesh_data_size)};
        if (!new_total)
        {
            return std::nullopt;
        }
        expected_data_size = *new_total;
        metadata.push_back(
            {.elements_size = *elements_size,
             .vertex_count = *vertex_count,
             .index_count = *index_count,
             .elements_type = *elements_type,
             .primitive_topology = *primitive_topology,
             .index_size = index_size});
    }
    if (offset != blob.size() || expected_data_size != data_size)
    {
        return std::nullopt;
    }

    size_t data_offset{metadata_offset - data_size};
    size_t metadata_index{};
    for (size_t lod_index{}; lod_index < lod_count; ++lod_index)
    {
        std::vector<Submesh> &lod{geometry.lods[lod_index]};
        lod.reserve(submesh_counts[lod_index]);
        for (u32 i{}; i < submesh_counts[lod_index]; ++i)
        {
            const detail::Metadata &entry{metadata[metadata_index++]};
            const size_t positions_size{static_cast<size_t>(entry.vertex_count) * sizeof(f32) * 3};
            const size_t elements_size{static_cast<size_t>(entry.elements_size) * entry.vertex_count};
            const size_t indices_size{static_cast<size_t>(entry.index_count) * entry.index_size};
            const std::optional<size_t> padded_positions_value{detail::padded_size(positions_size)};
            const std::optional<size_t> padded_elements_value{detail::padded_size(elements_size)};
            const std::optional<size_t> padded_indices_value{detail::padded_size(indices_size)};
            if (!padded_positions_value || !padded_elements_value || !padded_indices_value)
            {
                return std::nullopt;
            }
            const size_t padded_positions{*padded_positions_value};
            const size_t padded_elements{*padded_elements_value};
            const size_t padded_indices{*padded_indices_value};

            const std::span<const u8> positions{blob.subspan(data_offset, positions_size)};
            data_offset += padded_positions;
            const std::span<const u8> elements{blob.subspan(data_offset, elements_size)};
            data_offset += padded_elements;
            const std::span<const u8> indices{blob.subspan(data_offset, indices_size)};
            data_offset += padded_indices;
            lod.push_back(
                {.elements_size = entry.elements_size,
                 .vertex_count = entry.vertex_count,
                 .index_count = entry.index_count,
                 .elements_type = entry.elements_type,
                 .primitive_topology = entry.primitive_topology,
                 .index_size = entry.index_size,
                 .positions = positions,
                 .elements = elements,
                 .indices = indices});
        }
    }

    return geometry;
}

[[nodiscard]] inline auto read_texture(const std::span<const u8> blob) -> std::optional<Texture>
{
    size_t offset{};
    const std::optional<u32> width{detail::read_u32(blob, offset)};
    const std::optional<u32> height{detail::read_u32(blob, offset)};
    const std::optional<u32> array_size{detail::read_u32(blob, offset)};
    const std::optional<u32> flags{detail::read_u32(blob, offset)};
    const std::optional<u32> mip_levels{detail::read_u32(blob, offset)};
    const std::optional<u32> format{detail::read_u32(blob, offset)};
    if (!width || !height || !array_size || !flags || !mip_levels || !format || *width == 0 || *height == 0 ||
        *array_size == 0 || *mip_levels == 0)
    {
        return std::nullopt;
    }

    Texture texture{
        .width = *width,
        .height = *height,
        .array_size = *array_size,
        .flags = *flags,
        .mip_levels = *mip_levels,
        .format = *format,
    };
    const bool is_volume{(*flags & primal::content::TextureFlags::is_volume_map) != 0};
    texture.slices.resize(is_volume ? 1 : *array_size);
    u32 depth{*array_size};
    for (std::vector<TextureMip> &slice : texture.slices)
    {
        slice.reserve(*mip_levels);
        for (u32 mip{}; mip < *mip_levels; ++mip)
        {
            const std::optional<u32> row_pitch{detail::read_u32(blob, offset)};
            const std::optional<u32> slice_pitch{detail::read_u32(blob, offset)};
            const size_t depth_slices{is_volume ? depth : 1};
            if (!row_pitch || !slice_pitch || *slice_pitch > (blob.size() - offset) / depth_slices)
            {
                return std::nullopt;
            }
            const size_t data_size{static_cast<size_t>(*slice_pitch) * depth_slices};
            slice.push_back(
                {.row_pitch = *row_pitch, .slice_pitch = *slice_pitch, .bytes = blob.subspan(offset, data_size)});
            offset += data_size;
            depth = std::max(depth >> 1, 1u);
        }
    }

    if (offset != blob.size())
    {
        return std::nullopt;
    }
    return texture;
}

}
