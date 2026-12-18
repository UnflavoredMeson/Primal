// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ContentToEngine.h"

#include "Utilities/FreeList.h"
#include "Utilities/IOStream.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

import primal.shader_pack;

namespace primal::content
{
namespace
{

class GeometryHierarchyStream
{
  public:
    DISABLE_COPY_AND_MOVE(GeometryHierarchyStream);
    // Reads an existing hierarchy.
    explicit GeometryHierarchyStream(u8 *const buffer)
    {
        assert(buffer);
        set_pointers(buffer, *reinterpret_cast<const u32 *>(buffer));
    }

    // Starts a new hierarchy with the given number of LODs.
    GeometryHierarchyStream(u8 *const buffer, const u32 lods)
    {
        assert(buffer && lods && lods != u32_invalid_id);
        *reinterpret_cast<u32 *>(buffer) = lods;
        set_pointers(buffer, lods);
    }

    constexpr auto gpu_ids(const u32 lod, id::id_type *&ids, u32 &id_count) -> void
    {
        assert(lod < _lod_count);
        ids = &_gpu_ids[_lod_offsets[lod].offset];
        id_count = _lod_offsets[lod].count;
    }

    [[nodiscard]] constexpr auto lod_from_threshold(const f32 threshold) -> u32
    {
        assert(threshold >= 0);
        if (_lod_count == 1)
        {
            return 0;
        }

        for (u32 i{_lod_count - 1}; i > 0; --i)
        {
            if (_thresholds[i] <= threshold)
            {
                return i;
            }
        }

        return 0;
    }

    [[nodiscard]] constexpr auto lod_count() const -> u32
    {
        return _lod_count;
    }
    [[nodiscard]] constexpr auto thresholds() const -> f32 *
    {
        return _thresholds;
    }
    [[nodiscard]] constexpr auto lod_offsets() const -> LodOffset *
    {
        return _lod_offsets;
    }
    [[nodiscard]] constexpr auto gpu_ids() const -> id::id_type *
    {
        return _gpu_ids;
    }

  private:
    auto set_pointers(u8 *const buffer, const u32 lods) -> void
    {
        _lod_count = lods;
        _thresholds = reinterpret_cast<f32 *>(&buffer[sizeof(u32)]);
        _lod_offsets = reinterpret_cast<LodOffset *>(&_thresholds[_lod_count]);
        _gpu_ids = reinterpret_cast<id::id_type *>(&_lod_offsets[_lod_count]);
    }

    f32 *_thresholds;
    LodOffset *_lod_offsets;
    id::id_type *_gpu_ids;
    u32 _lod_count;
};

// NOTE: free_list relocates its items bitwise, which breaks std::unordered_map in libstdc++
//       (it can point into itself). Keeping the map on the heap makes the item relocatable.
struct NoexceptMap
{
    std::unique_ptr<std::unordered_map<u32, std::unique_ptr<u8[]>>> map{
        std::make_unique<std::unordered_map<u32, std::unique_ptr<u8[]>>>()};
    u64 serial{0};
};

// This constant indicates that an element in geometry_hierarchies is not a pointer, but a gpu_id
constexpr uintptr_t single_mesh_marker{static_cast<uintptr_t>(0x01)};
utl::free_list<u8 *> geometry_hierarchies;
std::shared_mutex geometry_mutex{};

utl::free_list<NoexceptMap> shader_groups;
std::mutex shader_mutex{};
u64 next_shader_group_serial{1};
ResourceBackend resource_backend{};

// NOTE: expects the same data as create_geometry_resource()
auto get_geometry_hierarchy_buffer_size(const void *const data) -> u32
{
    assert(data);
    utl::BlobStreamReader blob{static_cast<const u8 *>(data)};
    const u32 lod_count{blob.read<u32>()};
    assert(lod_count);
    blob.skip(sizeof(f32) * lod_count); // skip thresholds
    // add size of  lod_count, thresholds and lod offsets to the size of hierarchy.
    u32 size{static_cast<u32>(sizeof(u32) + (sizeof(f32) + sizeof(LodOffset)) * lod_count)};

    u32 mesh_count{0};
    for (u32 lod_idx{0}; lod_idx < lod_count; ++lod_idx)
    {
        mesh_count += blob.read<u32>();
    }

    size += sizeof(id::id_type) * mesh_count;

    return size;
}

// Creates a hierarchy stream for a geometry that has multiple LODs and/or multiple submeshes.
// NOTE: expects the same data as create_geometry_resource()
auto create_mesh_hierarchy(const void *const data) -> id::id_type
{
    assert(data);
    const u32 size{get_geometry_hierarchy_buffer_size(data)};
    u8 *const hierarchy_buffer{static_cast<u8 *>(std::malloc(size))};

    utl::BlobStreamReader blob{static_cast<const u8 *>(data)};
    const u32 lod_count{blob.read<u32>()};
    assert(lod_count);
    GeometryHierarchyStream stream{hierarchy_buffer, lod_count};

    for (u32 lod_idx{0}; lod_idx < lod_count; ++lod_idx)
    {
        stream.thresholds()[lod_idx] = blob.read<f32>();
    }

    u32 submesh_index{0};

    for (u32 lod_idx{0}; lod_idx < lod_count; ++lod_idx)
    {
        const u32 id_count{blob.read<u32>()};
        assert(id_count < (1 << 16));
        stream.lod_offsets()[lod_idx] = {
            .offset = static_cast<u16>(submesh_index),
            .count = static_cast<u16>(id_count),
        };
        submesh_index += id_count;
        assert(submesh_index < (1 << 16));
    }

    id::id_type *const gpu_ids{stream.gpu_ids()};
    assert(resource_backend.add_mesh);
    resource_backend.add_mesh(blob.position(), gpu_ids, submesh_index);

    [[maybe_unused]] const bool thresholds_are_ascending{[&]
                                                         {
                                                             f32 previous_threshold{stream.thresholds()[0]};
                                                             for (u32 i{1}; i < lod_count; ++i)
                                                             {
                                                                 if (stream.thresholds()[i] <= previous_threshold)
                                                                 {
                                                                     return false;
                                                                 }
                                                                 previous_threshold = stream.thresholds()[i];
                                                             }
                                                             return true;
                                                         }()};
    assert(thresholds_are_ascending);

    static_assert(alignof(void *) > 2, "We need the least significant bit for the single mesh marker.");
    const std::scoped_lock lock{geometry_mutex};
    return geometry_hierarchies.add(hierarchy_buffer);
}

// Creates a single submesh gpu_id
// NOTE: expects the same data as create_geometry_resource()
auto create_single_submesh(const void *const data) -> id::id_type
{
    assert(data);
    utl::BlobStreamReader blob{static_cast<const u8 *>(data)};
    // skip lod_count, lod_threshold, submesh_count
    blob.skip(sizeof(u32) + sizeof(f32) + sizeof(u32));
    id::id_type gpu_id{id::invalid_id};
    assert(resource_backend.add_mesh);
    resource_backend.add_mesh(blob.position(), &gpu_id, 1);
    assert(id::is_valid(gpu_id));

    // create a fake pointer and put it in the geometry_hierarchies.
    static_assert(sizeof(uintptr_t) > sizeof(id::id_type));
    constexpr u8 shift_bits{(sizeof(uintptr_t) - sizeof(id::id_type)) << 3};
    u8 *const fake_pointer{reinterpret_cast<u8 *>((static_cast<uintptr_t>(gpu_id) << shift_bits) | single_mesh_marker)};
    const std::scoped_lock lock{geometry_mutex};
    return geometry_hierarchies.add(fake_pointer);
}

// Determine if this geometry has a single lod with a single submesh
// NOTE: expects the same data as create_geometry_resource()
auto is_single_mesh(const void *const data) -> bool
{
    assert(data);
    utl::BlobStreamReader blob{static_cast<const u8 *>(data)};
    const u32 lod_count{blob.read<u32>()};
    assert(lod_count);
    if (lod_count > 1)
    {
        return false;
    }

    // skip over threshold
    blob.skip(sizeof(f32));
    const u32 submesh_count{blob.read<u32>()};
    assert(submesh_count);
    return submesh_count == 1;
}

constexpr auto gpu_id_from_fake_pointer(u8 *const pointer) -> id::id_type
{
    assert(reinterpret_cast<uintptr_t>(pointer) & single_mesh_marker);
    static_assert(sizeof(uintptr_t) > sizeof(id::id_type));
    constexpr u8 shift_bits{(sizeof(uintptr_t) - sizeof(id::id_type)) << 3};
    return (reinterpret_cast<uintptr_t>(pointer) >> shift_bits) & static_cast<uintptr_t>(id::invalid_id);
}

// NOTE: Expects 'data' to contain:
// struct{
//     u32 lod_count,
//     f32 lod_thresholds[lod_count],
//     u32 submesh_counts[lod_count],
//     u32 size_of_mesh_data,
//     struct{
//         u8 positions[sizeof(f32) * 3 * vertex_count],     // sizeof(positions) must be a multiple of 4 bytes. Pad if
//         needed. u8 elements[elements_size * vertex_count],        // sizeof(elements) must be a multiple of 4 bytes.
//         Pad if needed. u8 indices[index_size * index_count],             // sizeof(indices) must be a multiple of 4
//         bytes. Pad if needed.
//     } submesh_data[total_submesh_count]
//
//     struct{
//         u32 elements_size, u32 vertex_count,
//         u32 index_count, u32 elements_type, u32 primitive_topology
//      } submesh_info[total_submesh_count]
// } geometry;
//
// Output format:
//
// If geometry has more than one LOD or submesh:
// struct {
//     u32 lod_count,
//     f32 thresholds[lod_count],
//     struct {
//         u16 offset,
//         u16 count
//     } lod_offsets[lod_count],
//     id::id_type gpu_ids[total_number_of_submeshes]
// } geometry_hierarchy
//
// If geometry has a single LOD and submesh:
//
// (gpu_id << 32) | 0x01
//
[[nodiscard]] auto create_geometry_resource(const void *const data) -> id::id_type
{
    assert(data);
    return is_single_mesh(data) ? create_single_submesh(data) : create_mesh_hierarchy(data);
}

auto destroy_geometry_resource(const id::id_type id) -> void
{
    const std::scoped_lock lock{geometry_mutex};
    u8 *const pointer{geometry_hierarchies[id]};
    if (reinterpret_cast<uintptr_t>(pointer) & single_mesh_marker)
    {
        const id::id_type gpu_id{gpu_id_from_fake_pointer(pointer)};
        assert(resource_backend.remove_mesh);
        resource_backend.remove_mesh(&gpu_id, 1);
    }
    else
    {
        const GeometryHierarchyStream stream{pointer};
        const u32 lod_count{stream.lod_count()};
        const LodOffset lod_offset{stream.lod_offsets()[lod_count - 1]};
        const u32 gpu_id_count{static_cast<u32>(lod_offset.offset) + static_cast<u32>(lod_offset.count)};
        assert(resource_backend.remove_mesh);
        resource_backend.remove_mesh(stream.gpu_ids(), gpu_id_count);

        std::free(pointer);
    }

    geometry_hierarchies.remove(id);
}

// NOTE: expects data to contain
// struct {
//  id::id_type*        texture_ids;
//  material_surface    surface;
//  material_type::type type,
//  u32                 texture_count,
//  id::id_type         shader_ids[shader_type::count],
// } material_init_info
[[nodiscard]] auto create_material_resource(const void *const data) -> id::id_type
{
    assert(data);
    assert(resource_backend.add_material);
    return resource_backend.add_material(data);
}

auto destroy_material_resource(const id::id_type id) -> void
{
    assert(resource_backend.remove_material);
    resource_backend.remove_material(id);
}

// NOTE: expects data to contain
// struct {
//     u32 width, height, array_size (or depth), flags, mip_levels, format,
//     struct {
//         u32 row_pitch, slice_pitch,
//         u8 image[mip_level][slice_pitch * depth_per_mip],
//     } images[]
// } texture
[[nodiscard]] auto create_texture_resource(const void *const data) -> id::id_type
{
    assert(data);
    assert(resource_backend.add_texture);
    return resource_backend.add_texture(static_cast<const u8 *>(data));
}

auto destroy_texture_resource(const id::id_type id) -> void
{
    assert(resource_backend.remove_texture);
    resource_backend.remove_texture(id);
}

}

auto set_resource_backend(const ResourceBackend backend) -> void
{
    assert(backend.add_mesh && backend.remove_mesh);
    assert(backend.add_material && backend.remove_material);
    assert(backend.add_texture && backend.remove_texture);
    resource_backend = backend;
}

auto create_resource(const void *const data, const AssetType type) -> id::id_type
{
    assert(data);
    id::id_type id{id::invalid_id};

    switch (type)
    {
        case AssetType::animation:
        case AssetType::audio: break;
        case AssetType::material: id = create_material_resource(data); break;
        case AssetType::mesh: id = create_geometry_resource(data); break;
        case AssetType::skeleton: break;
        case AssetType::texture: id = create_texture_resource(data); break;
        case AssetType::unknown:
        case AssetType::count: break;
    }

    assert(id::is_valid(id));
    return id;
}

auto destroy_resource(const id::id_type id, const AssetType type) -> void
{
    assert(id::is_valid(id));
    switch (type)
    {
        case AssetType::animation:
        case AssetType::audio: break;
        case AssetType::material: destroy_material_resource(id); break;
        case AssetType::mesh: destroy_geometry_resource(id); break;
        case AssetType::skeleton: break;
        case AssetType::texture: destroy_texture_resource(id); break;
        default: assert(false); break;
    }
}

// NOTE: expect shaders to be an array of pointers to compiled_shaders
// NOTE: the editor is responsible for making sure that there are no duplicate shaders. If there are, we'll happily add
// them!
auto add_shader_group(const u8 *const *const shaders, const u32 num_shaders, const u32 *const keys) -> id::id_type
{
    assert(shaders && num_shaders && keys);
    NoexceptMap group;
    for (u32 i{0}; i < num_shaders; ++i)
    {
        assert(shaders[i]);
        const compiled_shader_ptr shader_ptr{reinterpret_cast<compiled_shader_ptr>(shaders[i])};
        const u64 size{shader_ptr->buffer_size()};
        std::unique_ptr<u8[]> shader{std::make_unique<u8[]>(size)};
        std::memcpy(shader.get(), shaders[i], size);
        (*group.map)[keys[i]] = std::move(shader);
    }
    const std::scoped_lock lock{shader_mutex};
    assert(next_shader_group_serial != 0);
    group.serial = next_shader_group_serial++;
    return shader_groups.add(std::move(group));
}

auto add_shader_pack(
    const std::span<const u8> blob,
    const graphics::GraphicsPlatform platform,
    std::vector<ShaderPackGroup> &groups) -> std::expected<void, ShaderPackError>
{
    groups.clear();
    std::vector<shader_pack::Group> pack_groups;
    const auto result{shader_pack::read(blob, platform, pack_groups)};
    if (!result)
    {
        return std::unexpected{result.error()};
    }

    std::vector<ShaderPackGroup> parsed_groups;
    parsed_groups.reserve(pack_groups.size());
    for (shader_pack::Group &group : pack_groups)
    {
        const id::id_type id{
            add_shader_group(group.shaders.data(), static_cast<u32>(group.shaders.size()), group.keys.data())};
        parsed_groups.emplace_back(ShaderPackGroup{.name = std::move(group.name), .id = id});
    }
    groups = std::move(parsed_groups);
    return {};
}

auto remove_shader_group(const id::id_type id) -> void
{
    const std::scoped_lock lock{shader_mutex};
    assert(id::is_valid(id));
    assert(shader_groups.contains(id));

    shader_groups[id].map->clear();
    shader_groups.remove(id);
}

auto update_shader_group(
    const id::id_type id,
    const u8 *const *const shaders,
    const u32 num_shaders,
    const u32 *const keys) -> void
{
    assert(shaders && num_shaders && keys);
    NoexceptMap replacement;
    for (u32 i{0}; i < num_shaders; ++i)
    {
        assert(shaders[i]);
        const compiled_shader_ptr shader_ptr{reinterpret_cast<compiled_shader_ptr>(shaders[i])};
        const u64 size{shader_ptr->buffer_size()};
        std::unique_ptr<u8[]> shader{std::make_unique<u8[]>(size)};
        std::memcpy(shader.get(), shaders[i], size);
        (*replacement.map)[keys[i]] = std::move(shader);
    }

    const std::scoped_lock lock{shader_mutex};
    assert(id::is_valid(id));
    assert(shader_groups.contains(id));
    replacement.serial = shader_groups[id].serial;
    shader_groups[id].map.swap(replacement.map);
}

auto shader_group_serial(const id::id_type id) -> u64
{
    const std::scoped_lock lock{shader_mutex};
    if (!shader_groups.contains(id))
    {
        return 0;
    }
    return shader_groups[id].serial;
}

auto get_shader(const id::id_type id, const u32 shader_key) -> compiled_shader_ptr
{
    const std::scoped_lock lock{shader_mutex};
    assert(id::is_valid(id));

    for (const auto &[key, value] : *shader_groups[id].map)
    {
        if (key == shader_key)
        {
            return reinterpret_cast<compiled_shader_ptr>(value.get());
        }
    }

    assert(false); // should never occure.
    return nullptr;
}

auto find_shader(const id::id_type id, const u64 serial, const u32 shader_key) -> compiled_shader_ptr
{
    if (!serial)
    {
        return nullptr;
    }

    const std::scoped_lock lock{shader_mutex};
    if (!shader_groups.contains(id))
    {
        return nullptr;
    }

    const NoexceptMap &group{shader_groups[id]};
    if (group.serial != serial)
    {
        return nullptr;
    }

    const auto shader{group.map->find(shader_key)};
    if (shader == group.map->end())
    {
        return nullptr;
    }
    return reinterpret_cast<compiled_shader_ptr>(shader->second.get());
}

auto get_submesh_gpu_ids(const id::id_type geometry_content_id, const u32 id_count, id::id_type *const gpu_ids) -> void
{
    const std::shared_lock lock{geometry_mutex};
    u8 *const pointer{geometry_hierarchies[geometry_content_id]};
    if (reinterpret_cast<uintptr_t>(pointer) & single_mesh_marker)
    {
        assert(id_count == 1);
        *gpu_ids = gpu_id_from_fake_pointer(pointer);
    }
    else
    {
        const GeometryHierarchyStream stream{pointer};

        [[maybe_unused]] const bool has_expected_gpu_id_count{
            [&]
            {
                const u32 lod_count{stream.lod_count()};
                const LodOffset lod_offset{stream.lod_offsets()[lod_count - 1]};
                const u32 gpu_id_count{static_cast<u32>(lod_offset.offset) + static_cast<u32>(lod_offset.count)};
                return gpu_id_count == id_count;
            }()};
        assert(has_expected_gpu_id_count);

        std::memcpy(gpu_ids, stream.gpu_ids(), sizeof(id::id_type) * id_count);
    }
}

auto get_lod_offsets(
    const id::id_type *const geometry_ids,
    const f32 *const thresholds,
    const u32 id_count,
    utl::vector<LodOffset> &offsets) -> void
{
    assert(geometry_ids && thresholds && id_count);
    assert(offsets.empty());

    const std::shared_lock lock{geometry_mutex};

    for (u32 i{0}; i < id_count; ++i)
    {
        u8 *const pointer{geometry_hierarchies[geometry_ids[i]]};
        if (reinterpret_cast<uintptr_t>(pointer) & single_mesh_marker)
        {
            offsets.emplace_back(LodOffset{.offset = 0, .count = 1});
        }
        else
        {
            GeometryHierarchyStream stream{pointer};
            const u32 lod{stream.lod_from_threshold(thresholds[i])};
            offsets.emplace_back(stream.lod_offsets()[lod]);
        }
    }
}
}
