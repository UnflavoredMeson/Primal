// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "AssetFile.h"
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "ImportTypes.h"
#include "JsonFile.h"

#include <optional>
#include <string>

// How an asset is made from its sources. The asset keeps it (AssetInfo::settings) for the next import.
namespace primal::editor::model
{

struct MeshImportSettings
{
    bool calculate_normals{false}; // instead of those in the file
    bool calculate_tangents{true};
    f32 smoothing_angle{178.f}; // in degrees; edges that are sharper get a normal for each side
    bool reverse_handedness{false};
    bool coalesce_meshes{false}; // one mesh of all that have the same LOD and material

    [[nodiscard]] auto operator==(const MeshImportSettings &) const -> bool = default;
};

struct TextureImportSettings
{
    tools::TextureShape shape{tools::TextureShape::flat};
    tools::TextureFormat format{tools::TextureFormat::automatic};
    tools::ColorSpace color_space{tools::ColorSpace::automatic};
    bool is_normal_map{false};
    u32 mip_levels{0};         // 0: all of them
    f32 alpha_threshold{0.5f}; // BC1 has only opaque and clear pixels
    // Of a cube.
    u32 cubemap_size{256};
    bool mirror_cubemap{true};
    bool prefilter_cubemap{true}; // the two maps of an environment light instead of the picture

    [[nodiscard]] auto operator==(const TextureImportSettings &) const -> bool = default;
};

// Makes two assets that belong together, the specular map and the diffuse one.
[[nodiscard]] constexpr auto is_environment_light(const TextureImportSettings &settings) -> bool
{
    return settings.shape == tools::TextureShape::cube && settings.prefilter_cubemap;
}

// Which LOD group of its file a mesh is. An empty name is the only one of its file. Groups can have the same name:
// `number` counts those before it.
struct LodGroupKey
{
    std::string name;
    u32 number{0};

    [[nodiscard]] auto operator==(const LodGroupKey &) const -> bool = default;
};

// One half of an environment light, and its other one.
struct IblLink
{
    tools::IblMap map{tools::IblMap::specular};
    Guid other;

    [[nodiscard]] auto operator==(const IblLink &) const -> bool = default;
};

[[nodiscard]] auto settings_json(const MeshImportSettings &settings, const LodGroupKey &group) -> json_value;
[[nodiscard]] auto settings_json(const TextureImportSettings &settings, const std::optional<IblLink> &link)
    -> json_value;
// What is missing or can't be has its default.
[[nodiscard]] auto mesh_settings_of(const AssetInfo &asset) -> MeshImportSettings;
[[nodiscard]] auto lod_group_of(const AssetInfo &asset) -> LodGroupKey;
[[nodiscard]] auto texture_settings_of(const AssetInfo &asset) -> TextureImportSettings;
[[nodiscard]] auto ibl_link_of(const AssetInfo &asset) -> std::optional<IblLink>;

}
