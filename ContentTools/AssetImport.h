// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Geometry.h"
#include "PrimitiveMesh.h"

#include <expected>
#include <filesystem>
#include <vector>

// From a source file to the bytes that content::create_resource() takes: what PrimalImport and the editor have in
// common.
namespace primal::tools
{

// The log has the details.
enum class AssetImportError : u32
{
    input,      // the source can't be read, or not with these settings
    processing, // the source is fine, making the asset from it failed
};

enum class TextureFormat : u32
{
    automatic,
    bc1,
    bc3,
    bc4,
    bc5,
    bc6h,
    bc7,
    rgba8,
    rgba16f,
    rgba32f,
};

enum class ColorSpace : u32
{
    automatic,
    srgb,
    linear,
};

struct ImageSettings
{
    std::filesystem::path source;
    TextureFormat format{TextureFormat::automatic};
    ColorSpace color_space{ColorSpace::automatic};
    bool normal_map{};
    u32 mip_levels{}; // 0: all of them
    f32 alpha_threshold{0.5f};
};

enum class IblMap : u32
{
    diffuse,
    specular,
};

[[nodiscard]] auto import_image(const ImageSettings &settings) -> std::expected<std::vector<u8>, AssetImportError>;
// One half of the image-based light of an environment map. Needs a Vulkan device, like make_brdf_lut().
[[nodiscard]] auto import_ibl_map(const std::filesystem::path &source, IblMap map, bool mirror)
    -> std::expected<std::vector<u8>, AssetImportError>;
[[nodiscard]] auto make_brdf_lut() -> std::expected<std::vector<u8>, AssetImportError>;

// The meshes of an FBX file with their normals, tangents and indices. Each LOD group is an asset, see pack_mesh().
[[nodiscard]] auto import_fbx(
    const std::filesystem::path &source,
    const GeometryImportSettings &settings,
    Progression *progress) -> std::expected<Scene, AssetImportError>;
[[nodiscard]] auto import_primitive(const PrimitiveInitInfo &info, f32 smoothing_angle)
    -> std::expected<std::vector<u8>, AssetImportError>;
[[nodiscard]] auto pack_mesh(const LodGroup &group) -> std::expected<std::vector<u8>, AssetImportError>;

}
