// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"

namespace primal::content
{

struct AssetType
{
    enum Type : u32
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
};

struct TextureFlags
{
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

struct LodOffset
{
    u16 offset;
    u16 count;
};

PRIMAL_API auto create_resource(const void *const data, AssetType::Type type) -> id::id_type;
PRIMAL_API void destroy_resource(id::id_type id, AssetType::Type type);

PRIMAL_API auto add_shader_group(const u8 *const *shaders, u32 num_shaders, const u32 *const keys) -> id::id_type;
PRIMAL_API void remove_shader_group(id::id_type id);
PRIMAL_API auto get_shader(id::id_type id, u32 shader_key) -> compiled_shader_ptr;

PRIMAL_API void get_submesh_gpu_ids(id::id_type geometry_content_id, u32 id_count, id::id_type *const gpu_ids);
PRIMAL_API void get_lod_offsets(
    const id::id_type *const geometry_ids,
    const f32 *const thresholds,
    u32 id_count,
    utl::vector<LodOffset> &offsets);
}
