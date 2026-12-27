// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Geometry.h"
#include "ImportTypes.h"
#include "PrimitiveMesh.h"

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

// From a source file to the bytes that content::create_resource() takes: what PrimalImport and the editor have in
// common.
namespace primal::tools
{

struct ImageSettings
{
    std::vector<std::filesystem::path> sources; // of one size and format
    TextureShape shape{TextureShape::flat};
    TextureFormat format{TextureFormat::automatic};
    ColorSpace color_space{ColorSpace::automatic};
    bool normal_map{};
    u32 mip_levels{}; // 0: all of them
    f32 alpha_threshold{0.5f};
    u32 cubemap_size{256}; // of a cube that isn't made from faces, like the next one
    bool mirror_cubemap{};
};

[[nodiscard]] auto import_image(const ImageSettings &settings) -> std::expected<std::vector<u8>, AssetImportError>;
// One half of the image-based light of an environment map. Needs a Vulkan device, like make_brdf_lut().
[[nodiscard]] auto import_ibl_map(std::span<const std::filesystem::path> sources, IblMap map, bool mirror)
    -> std::expected<std::vector<u8>, AssetImportError>;
[[nodiscard]] auto make_brdf_lut() -> std::expected<std::vector<u8>, AssetImportError>;

// The meshes of an FBX file with their normals, tangents and indices. Each LOD group is an asset, see pack_mesh().
[[nodiscard]] auto import_fbx(
    const std::filesystem::path &source,
    const GeometryImportSettings &settings,
    Progression *progress) -> std::expected<Scene, AssetImportError>;
// The names of the LOD groups that import_fbx() would make, much faster.
[[nodiscard]] auto list_lod_groups(const std::filesystem::path &source, const GeometryImportSettings &settings)
    -> std::expected<std::vector<std::string>, AssetImportError>;
[[nodiscard]] auto import_primitive(const PrimitiveInitInfo &info, f32 smoothing_angle)
    -> std::expected<std::vector<u8>, AssetImportError>;
[[nodiscard]] auto pack_mesh(const LodGroup &group) -> std::expected<std::vector<u8>, AssetImportError>;

}
