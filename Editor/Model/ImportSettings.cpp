// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ImportSettings.h"

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>
#include <utility>

namespace primal::editor::model
{
namespace
{

constexpr std::array shape_names{
    std::pair{tools::TextureShape::flat, std::string_view{"flat"}},
    std::pair{tools::TextureShape::volume, std::string_view{"volume"}},
    std::pair{tools::TextureShape::cube, std::string_view{"cube"}}};
constexpr std::array format_names{
    std::pair{tools::TextureFormat::automatic, std::string_view{"automatic"}},
    std::pair{tools::TextureFormat::bc1, std::string_view{"bc1"}},
    std::pair{tools::TextureFormat::bc3, std::string_view{"bc3"}},
    std::pair{tools::TextureFormat::bc4, std::string_view{"bc4"}},
    std::pair{tools::TextureFormat::bc5, std::string_view{"bc5"}},
    std::pair{tools::TextureFormat::bc6h, std::string_view{"bc6h"}},
    std::pair{tools::TextureFormat::bc7, std::string_view{"bc7"}},
    std::pair{tools::TextureFormat::rgba8, std::string_view{"rgba8"}},
    std::pair{tools::TextureFormat::rgba16f, std::string_view{"rgba16f"}},
    std::pair{tools::TextureFormat::rgba32f, std::string_view{"rgba32f"}}};
constexpr std::array color_space_names{
    std::pair{tools::ColorSpace::automatic, std::string_view{"automatic"}},
    std::pair{tools::ColorSpace::srgb, std::string_view{"srgb"}},
    std::pair{tools::ColorSpace::linear, std::string_view{"linear"}}};
constexpr std::array map_names{
    std::pair{tools::IblMap::diffuse, std::string_view{"diffuse"}},
    std::pair{tools::IblMap::specular, std::string_view{"specular"}}};

template <class T, size_t count>
auto name_of(const std::array<std::pair<T, std::string_view>, count> &names, const T value) -> std::string_view
{
    const auto found{std::ranges::find(names, value, &std::pair<T, std::string_view>::first)};
    return found != names.end() ? found->second : names.front().second;
}

// These leave the value alone when the key is missing or holds something else.
auto read(const json_value &json, const std::string_view key, bool &value) -> void
{
    if (const auto found{json.find(key)}; found != json.end() && found->is_boolean())
    {
        value = found->get<bool>();
    }
}

auto read(const json_value &json, const std::string_view key, f32 &value) -> void
{
    if (const auto found{json.find(key)}; found != json.end())
    {
        value = to_f32(*found).value_or(value);
    }
}

auto read(const json_value &json, const std::string_view key, u32 &value) -> void
{
    if (const auto found{json.find(key)};
        found != json.end() && found->is_number_integer() && *found >= 0 && *found <= std::numeric_limits<u32>::max())
    {
        value = found->get<u32>();
    }
}

auto read(const json_value &json, const std::string_view key, std::string &value) -> void
{
    if (const auto found{json.find(key)}; found != json.end() && found->is_string())
    {
        value = found->get<std::string>();
    }
}

template <class T, size_t count>
auto read(
    const json_value &json,
    const std::string_view key,
    const std::array<std::pair<T, std::string_view>, count> &names,
    T &value) -> bool
{
    std::string text;
    read(json, key, text);
    const auto found{std::ranges::find(names, text, &std::pair<T, std::string_view>::second)};
    if (found == names.end())
    {
        return false;
    }
    value = found->first;
    return true;
}

}

auto settings_json(const MeshImportSettings &settings, const LodGroupKey &group) -> json_value
{
    json_value json = json_value::object(); // braces would make an array of it
    if (!group.name.empty())
    {
        json["group"] = group.name;
        json["group_number"] = group.number;
    }
    json["calculate_normals"] = settings.calculate_normals;
    json["calculate_tangents"] = settings.calculate_tangents;
    json["smoothing_angle"] = to_json(settings.smoothing_angle);
    json["reverse_handedness"] = settings.reverse_handedness;
    json["coalesce_meshes"] = settings.coalesce_meshes;
    return json;
}

auto settings_json(const TextureImportSettings &settings, const std::optional<IblLink> &link) -> json_value
{
    json_value json = json_value::object(); // braces would make an array of it
    json["shape"] = name_of(shape_names, settings.shape);
    json["format"] = name_of(format_names, settings.format);
    json["color_space"] = name_of(color_space_names, settings.color_space);
    json["is_normal_map"] = settings.is_normal_map;
    json["mip_levels"] = settings.mip_levels;
    json["alpha_threshold"] = to_json(settings.alpha_threshold);
    json["cubemap_size"] = settings.cubemap_size;
    json["mirror_cubemap"] = settings.mirror_cubemap;
    json["prefilter_cubemap"] = settings.prefilter_cubemap;
    if (link)
    {
        json["environment_map"] = name_of(map_names, link->map);
        json["other_map"] = to_text(link->other);
    }
    return json;
}

auto mesh_settings_of(const AssetInfo &asset) -> MeshImportSettings
{
    MeshImportSettings settings;
    read(asset.settings, "calculate_normals", settings.calculate_normals);
    read(asset.settings, "calculate_tangents", settings.calculate_tangents);
    read(asset.settings, "smoothing_angle", settings.smoothing_angle);
    read(asset.settings, "reverse_handedness", settings.reverse_handedness);
    read(asset.settings, "coalesce_meshes", settings.coalesce_meshes);
    return settings;
}

auto lod_group_of(const AssetInfo &asset) -> LodGroupKey
{
    LodGroupKey group;
    read(asset.settings, "group", group.name);
    read(asset.settings, "group_number", group.number);
    return group;
}

auto texture_settings_of(const AssetInfo &asset) -> TextureImportSettings
{
    TextureImportSettings settings;
    read(asset.settings, "shape", shape_names, settings.shape);
    read(asset.settings, "format", format_names, settings.format);
    read(asset.settings, "color_space", color_space_names, settings.color_space);
    read(asset.settings, "is_normal_map", settings.is_normal_map);
    read(asset.settings, "mip_levels", settings.mip_levels);
    read(asset.settings, "alpha_threshold", settings.alpha_threshold);
    read(asset.settings, "cubemap_size", settings.cubemap_size);
    read(asset.settings, "mirror_cubemap", settings.mirror_cubemap);
    read(asset.settings, "prefilter_cubemap", settings.prefilter_cubemap);
    return settings;
}

auto ibl_link_of(const AssetInfo &asset) -> std::optional<IblLink>
{
    IblLink link;
    std::string other;
    read(asset.settings, "other_map", other);
    const auto guid{guid_from_text(other)};
    if (asset.kind != AssetKind::texture || !read(asset.settings, "environment_map", map_names, link.map) || !guid)
    {
        return std::nullopt;
    }
    link.other = *guid;
    return link;
}

}
