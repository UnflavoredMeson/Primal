// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Graphics/Renderer.h"
#include "Utilities/Utilities.h"

#include <expected>
#include <span>
#include <string>
#include <vector>

namespace primal::content
{

enum class AssetType : u32
{
    unknown = 0,
    animation,
    audio,
    material,
    mesh,
    skeleton,
    texture,

    count
};

// The formats that create_resource() reads. Raise one when its bytes change: imported assets of the older format then
// ask to be imported again instead of being misread.
inline constexpr u32 mesh_data_version{1};
inline constexpr u32 texture_data_version{1};

struct TextureFlags
{
    // Kept unscoped so the flags can be combined directly as a u32 bitmask.
    enum Flags : u32
    {
        is_hdr = 0x01,
        has_alpha = 0x02,
        is_premultiplied_alpha = 0x04,
        is_imported_as_normal_map = 0x08,
        is_cube_map = 0x10,
        is_volume_map = 0x20,
        is_srgb = 0x40,
    };
};

struct CompiledShader
{
    static constexpr u32 hash_length{16};
    constexpr auto byte_code_size() const -> u64
    {
        return _byte_code_size;
    }
    constexpr auto hash() const -> const u8 *
    {
        return &_hash[0];
    }
    constexpr auto byte_code() const -> const u8 *
    {
        return &_byte_code;
    }
    constexpr auto buffer_size() const -> u64
    {
        return sizeof(_byte_code_size) + hash_length + _byte_code_size;
    }
    constexpr static auto buffer_size(u64 size) -> u64
    {
        return sizeof(_byte_code_size) + hash_length + size;
    }

  private:
    u64 _byte_code_size;
    u8 _hash[hash_length];
    u8 _byte_code;
};
using compiled_shader_ptr = const CompiledShader *;

struct ShaderPackGroup
{
    std::string name;
    id::id_type id{id::invalid_id};
};

enum class ShaderPackError : u8
{
    not_a_pack,
    wrong_version,
    platform_missing,
    damaged,
    misaligned,
};

[[nodiscard]] constexpr auto shader_variant_key(const graphics::ShaderType::Type type, const u32 elements_type) -> u32
{
    return type == graphics::ShaderType::vertex ? elements_type : u32_invalid_id;
}

struct LodOffset
{
    u16 offset;
    u16 count;
};

struct ResourceBackend
{
    auto (*add_mesh)(const u8 *, id::id_type *, u32) -> void;
    auto (*remove_mesh)(const id::id_type *, u32) -> void;
    auto (*add_material)(const void *) -> id::id_type;
    auto (*remove_material)(id::id_type) -> void;
    auto (*add_texture)(const u8 *) -> id::id_type;
    auto (*remove_texture)(id::id_type) -> void;
};

auto set_resource_backend(ResourceBackend backend) -> void;

PRIMAL_API auto create_resource(const void *const data, AssetType type) -> id::id_type;
PRIMAL_API auto destroy_resource(id::id_type id, AssetType type) -> void;

PRIMAL_API auto add_shader_group(const u8 *const *shaders, u32 num_shaders, const u32 *const keys) -> id::id_type;
PRIMAL_API auto remove_shader_group(id::id_type id) -> void;
PRIMAL_API auto update_shader_group(id::id_type id, const u8 *const *shaders, u32 num_shaders, const u32 *const keys)
    -> void;
[[nodiscard]] PRIMAL_API auto shader_group_serial(id::id_type id) -> u64;
PRIMAL_API auto get_shader(id::id_type id, u32 shader_key) -> compiled_shader_ptr;
[[nodiscard]] PRIMAL_API auto find_shader(id::id_type id, u64 serial, u32 shader_key) -> compiled_shader_ptr;
[[nodiscard]] PRIMAL_API auto add_shader_pack(
    std::span<const u8> blob,
    graphics::GraphicsPlatform platform,
    std::vector<ShaderPackGroup> &groups) -> std::expected<void, ShaderPackError>;

PRIMAL_API auto get_submesh_gpu_ids(id::id_type geometry_content_id, u32 id_count, id::id_type *const gpu_ids) -> void;
PRIMAL_API auto get_lod_offsets(
    const id::id_type *const geometry_ids,
    const f32 *const thresholds,
    u32 id_count,
    utl::vector<LodOffset> &offsets) -> void;
}
