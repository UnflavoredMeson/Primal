// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
module;

#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"
#include "Content/ContentToEngine.h"
#include "Graphics/Renderer.h"

#include <array>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Shader packs: material shaders compiled offline, with their variants, for one or more backends. import
// primal.shader_pack;
//
// A pack holds shader groups. A group is one entry point of one stage, with one variant per key
// (content::shader_variant_key()). Every variant is stored for each backend in the pack, so the loader picks the active
// one at run time and a built game needs no shader compiler. The shader compiler's compile_shader_pack() writes packs
// from a manifest (*.shaders), and content::add_shader_pack() loads one.
//
// Layout (little endian; every block starts at an 8-byte aligned offset, zero padding after it):
//
//     Header                     magic "PSHP", version, group_count, platform_mask
//     group_count times:
//         GroupHeader            type (graphics::ShaderType), variant_count, name_length
//         char name[name_length] UTF-8, no terminator
//         u32 keys[variant_count]
//         for each backend in platform_mask in GraphicsPlatform order:
//             variant_count content::CompiledShader records (u64 byte code size, hash, byte code)
//
// The records are used in place, so a blob given to read() must be 8-byte aligned and outlive the result.
export module primal.shader_pack;

export namespace primal::content::shader_pack
{

inline constexpr u32 magic_value{0x50485350}; // "PSHP" (little endian)
inline constexpr u32 current_version{1};
inline constexpr u64 alignment{sizeof(u64)};
inline constexpr u32 platform_count{2}; // graphics::GraphicsPlatform::direct3d12 and vulkan

struct Header
{
    u32 magic;
    u32 version;
    u32 group_count;
    u32 platform_mask;
};

struct GroupHeader
{
    u32 type;
    u32 variant_count;
    u32 name_length;
    u32 reserved;
};

[[nodiscard]] constexpr auto platform_bit(const graphics::GraphicsPlatform platform) -> u32
{
    const u32 index{std::to_underlying(platform)};
    return index < platform_count ? 1u << index : 0;
}

struct Group
{
    std::string name;
    graphics::ShaderType::Type type{graphics::ShaderType::count};
    std::vector<u32> keys;
    std::vector<const u8 *> shaders;
};

[[nodiscard]] PRIMAL_API auto read(
    std::span<const u8> blob,
    graphics::GraphicsPlatform platform,
    std::vector<Group> &groups) -> std::expected<void, ShaderPackError>;

struct GroupData
{
    std::string name;
    graphics::ShaderType::Type type{graphics::ShaderType::count};
    std::vector<u32> keys;
    std::array<std::vector<std::span<const u8>>, platform_count> shaders;
};

[[nodiscard]] PRIMAL_API auto write(std::span<const GroupData> groups) -> std::vector<u8>;

}
