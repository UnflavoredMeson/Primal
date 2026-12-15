// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from the FBX SDK importer to ufbx by Charles Smith (2026).
#include "FbxImporter.h"

#include "Core/Log.h"

#include <ufbx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <utility>

namespace primal::tools
{
namespace
{

struct SceneDeleter
{
    auto operator()(ufbx_scene *scene) const -> void
    {
        ::ufbx_free_scene(scene);
    }
};

using scene_ptr = std::unique_ptr<ufbx_scene, SceneDeleter>;

auto to_string(const ufbx_string &value) -> std::string
{
    return {value.data, value.length};
}

auto normalize(const ufbx_vec3 &value) -> ufbx_vec3
{
    const ufbx_real length{std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z)};
    if (length == 0.0)
    {
        return value;
    }
    return {.x = value.x / length, .y = value.y / length, .z = value.z / length};
}

auto to_v3(const ufbx_vec3 &value, const ufbx_real scale = 1.0) -> math::v3
{
    return {
        .x = static_cast<f32>(value.x * scale),
        .y = static_cast<f32>(value.y * scale),
        .z = static_cast<f32>(value.z * scale),
    };
}

class SceneBuilder
{
  public:
    SceneBuilder(const ufbx_scene &source, const GeometryImportSettings &settings, Progression *const progress)
        : _source{source}
        , _settings{settings}
        , _progress{progress}
        , _meters_per_unit{source.settings.unit_meters}
    {
    }

    [[nodiscard]] auto build() -> Scene
    {
        const ufbx_node *const root{_source.root_node};
        if (!root)
        {
            return {};
        }

        if (_settings.coalesce_meshes)
        {
            LodGroup group{};
            for (const ufbx_node *const child : root->children)
            {
                collect_meshes(*child, group.meshes, 0, -1.f);
            }
            if (!group.meshes.empty())
            {
                group.name = group.meshes.front().name;
                _scene.lod_groups.emplace_back(std::move(group));
            }
        }
        else
        {
            for (const ufbx_node *const child : root->children)
            {
                LodGroup group{};
                collect_meshes(*child, group.meshes, 0, -1.f);
                if (!group.meshes.empty())
                {
                    group.name = group.meshes.front().name;
                    _scene.lod_groups.emplace_back(std::move(group));
                }
            }
        }
        return std::move(_scene);
    }

  private:
    auto collect_meshes(const ufbx_node &node, utl::vector<Mesh> &meshes, const u32 lod_id, const f32 threshold) -> void
    {
        bool contains_lod_group{};
        for (const ufbx_element *const attribute : node.all_attribs)
        {
            if (const ufbx_mesh *const mesh{::ufbx_as_mesh(attribute)})
            {
                collect_mesh(node, *mesh, meshes, lod_id, threshold);
            }
            else if (const ufbx_lod_group *const lod_group{::ufbx_as_lod_group(attribute)})
            {
                collect_lod_group(node, *lod_group);
                contains_lod_group = true;
            }
        }

        if (!contains_lod_group)
        {
            for (const ufbx_node *const child : node.children)
            {
                collect_meshes(*child, meshes, lod_id, threshold);
            }
        }
    }

    auto collect_lod_group(const ufbx_node &node, const ufbx_lod_group &source_group) -> void
    {
        LodGroup group{};
        group.name = node.name.length > 0 ? to_string(node.name) : to_string(source_group.name);
        for (size_t level{0}; level < node.children.count; ++level)
        {
            f32 threshold{-1.f};
            if (level > 0 && level < source_group.lod_levels.count)
            {
                threshold = static_cast<f32>(source_group.lod_levels[level].distance * _meters_per_unit);
            }
            const u32 lod_id{static_cast<u32>(level)};
            collect_meshes(*node.children[level], group.meshes, lod_id, threshold);
        }

        if (!group.meshes.empty())
        {
            _scene.lod_groups.emplace_back(std::move(group));
        }
    }

    auto collect_mesh(
        const ufbx_node &node,
        const ufbx_mesh &source_mesh,
        utl::vector<Mesh> &meshes,
        const u32 lod_id,
        const f32 threshold) -> void
    {
        Mesh mesh{};
        mesh.lod_id = lod_id;
        mesh.lod_threshold = threshold;
        mesh.name = node.name.length > 0 ? to_string(node.name) : to_string(source_mesh.name);
        if (!read_mesh_data(node, source_mesh, mesh))
        {
            return;
        }

        meshes.emplace_back(std::move(mesh));
        if (_progress)
        {
            _progress->callback(_progress->value(), _progress->max_value() + 1);
        }
    }

    [[nodiscard]] auto read_mesh_data(const ufbx_node &node, const ufbx_mesh &source_mesh, Mesh &mesh) const -> bool
    {
        if (source_mesh.num_faces == 0 || !source_mesh.vertex_position.exists)
        {
            return false;
        }

        const bool reverse_handedness{_settings.reverse_handedness != 0};
        const ufbx_matrix &world_transform{node.geometry_to_world};
        const ufbx_matrix normal_transform{::ufbx_matrix_for_normals(&world_transform)};
        utl::vector<u32> triangle_corners(source_mesh.max_face_triangles * 3);
        utl::vector<u32> corners;
        corners.reserve(source_mesh.num_triangles * 3);
        utl::vector<u32> vertex_map(source_mesh.vertex_position.values.count, u32_invalid_id);
        const bool has_materials{source_mesh.face_material.count == source_mesh.num_faces};
        constexpr std::array<u32, 3> forward_corners{0, 1, 2};
        constexpr std::array<u32, 3> reversed_corners{0, 2, 1};
        const std::array<u32, 3> &corner_order{reverse_handedness ? reversed_corners : forward_corners};

        for (size_t face_index{0}; face_index < source_mesh.num_faces; ++face_index)
        {
            const ufbx_face face{source_mesh.faces[face_index]};
            const u32 triangle_count{
                ::ufbx_triangulate_face(triangle_corners.data(), triangle_corners.size(), &source_mesh, face)};
            for (u32 triangle{}; triangle < triangle_count; ++triangle)
            {
                const u32 base{triangle * 3};
                for (const u32 offset : corner_order)
                {
                    const u32 corner{triangle_corners[base + offset]};
                    const u32 source_vertex{source_mesh.vertex_position.indices[corner]};
                    if (vertex_map[source_vertex] == u32_invalid_id)
                    {
                        vertex_map[source_vertex] = static_cast<u32>(mesh.positions.size());
                        math::v3 position{to_v3(
                            ::ufbx_transform_position(
                                &world_transform, source_mesh.vertex_position.values[source_vertex]),
                            _meters_per_unit)};
                        if (reverse_handedness)
                        {
                            position.z = -position.z;
                        }
                        mesh.positions.emplace_back(position);
                    }
                    mesh.raw_indices.emplace_back(vertex_map[source_vertex]);
                    corners.emplace_back(corner);
                }
            }

            if (has_materials)
            {
                const u32 material_index{source_mesh.face_material[face_index]};
                for (u32 i{0}; i < triangle_count; ++i)
                {
                    mesh.material_indices.emplace_back(material_index);
                }
                if (triangle_count > 0 &&
                    std::find(mesh.material_used.begin(), mesh.material_used.end(), material_index) ==
                        mesh.material_used.end())
                {
                    mesh.material_used.emplace_back(material_index);
                }
            }
        }

        if (mesh.raw_indices.empty())
        {
            return false;
        }

        const auto mirror = [reverse_handedness](const ufbx_vec3 &value) -> ufbx_vec3
        { return reverse_handedness ? ufbx_vec3{.x = value.x, .y = value.y, .z = -value.z} : value; };

        if (!_settings.calculate_normals && source_mesh.vertex_normal.exists)
        {
            for (const u32 corner : corners)
            {
                const ufbx_vec3 normal{
                    ::ufbx_transform_direction(&normal_transform, source_mesh.vertex_normal[corner])};
                math::v3 transformed{to_v3(normalize(normal))};
                if (reverse_handedness)
                {
                    transformed.z = -transformed.z;
                }
                mesh.normals.emplace_back(transformed);
            }
        }

        if (!_settings.calculate_tangents && source_mesh.vertex_tangent.exists && source_mesh.vertex_bitangent.exists &&
            source_mesh.vertex_normal.exists)
        {
            for (const u32 corner : corners)
            {
                const ufbx_vec3 normal{mirror(source_mesh.vertex_normal[corner])};
                const ufbx_vec3 tangent{mirror(source_mesh.vertex_tangent[corner])};
                const ufbx_vec3 bitangent{mirror(source_mesh.vertex_bitangent[corner])};
                const ufbx_vec3 normal_cross_tangent{
                    .x = normal.y * tangent.z - normal.z * tangent.y,
                    .y = normal.z * tangent.x - normal.x * tangent.z,
                    .z = normal.x * tangent.y - normal.y * tangent.x,
                };
                const f32 handedness{
                    normal_cross_tangent.x * bitangent.x + normal_cross_tangent.y * bitangent.y +
                                normal_cross_tangent.z * bitangent.z <
                            0.0
                        ? -1.f
                        : 1.f};
                math::v3 transformed_tangent{to_v3(normalize(::ufbx_transform_direction(&world_transform, tangent)))};
                if (reverse_handedness)
                {
                    transformed_tangent.z = -transformed_tangent.z;
                }
                mesh.tangents.emplace_back(
                    transformed_tangent.x, transformed_tangent.y, transformed_tangent.z, -handedness);
            }
        }

        mesh.uv_sets.resize(source_mesh.uv_sets.count);
        for (size_t uv_set_index{0}; uv_set_index < source_mesh.uv_sets.count; ++uv_set_index)
        {
            const ufbx_vertex_vec2 &uv_set{source_mesh.uv_sets[uv_set_index].vertex_uv};
            for (const u32 corner : corners)
            {
                const ufbx_vec2 uv{uv_set[corner]};
                mesh.uv_sets[uv_set_index].emplace_back(static_cast<f32>(uv.x), 1.f - static_cast<f32>(uv.y));
            }
        }
        return true;
    }

    const ufbx_scene &_source;
    const GeometryImportSettings &_settings;
    Progression *_progress;
    const ufbx_real _meters_per_unit;
    Scene _scene{};
};

auto utf8_path(const std::filesystem::path &path) -> std::string
{
    const std::u8string value{path.u8string()};
    std::string result;
    result.reserve(value.size());
    for (const char8_t character : value)
    {
        result.push_back(static_cast<char>(character));
    }
    return result;
}

}

auto load_fbx(const std::filesystem::path &file, const GeometryImportSettings &settings, Progression *const progress)
    -> std::expected<Scene, FbxImportError>
{
    const std::string file_name{utf8_path(file)};
    ufbx_load_opts options{};
    options.generate_missing_normals = true;
    options.ignore_animation = !settings.import_animations;
    options.ignore_embedded = !settings.import_embedded_textures;

    ufbx_error error{};
    const scene_ptr loaded{::ufbx_load_file_len(file_name.data(), file_name.size(), &options, &error)};
    if (!loaded)
    {
        std::array<char, 1024> description{};
        ::ufbx_format_error(description.data(), description.size(), &error);
        log::error(log::Category::content, "Could not load FBX '{}': {}", file_name, description.data());
        return std::unexpected{
            error.type == UFBX_ERROR_FILE_NOT_FOUND ? FbxImportError::file_not_found : FbxImportError::bad_file};
    }

    Scene result{SceneBuilder{*loaded, settings, progress}.build()};
    if (result.lod_groups.empty())
    {
        log::error(log::Category::content, "FBX file '{}' contains no meshes", file_name);
        return std::unexpected{FbxImportError::no_meshes};
    }
    return result;
}

auto summarize(const Scene &scene) -> std::vector<LodGroupSummary>
{
    std::vector<LodGroupSummary> result;
    result.reserve(scene.lod_groups.size());
    for (const LodGroup &group : scene.lod_groups)
    {
        LodGroupSummary &summary{result.emplace_back()};
        summary.name = group.name;
        std::set<std::pair<u32, std::string>> logical_meshes;
        for (const Mesh &mesh : group.meshes)
        {
            logical_meshes.emplace(mesh.lod_id, mesh.name);
            summary.vertex_count += static_cast<u32>(mesh.vertices.size());
            summary.index_count += static_cast<u32>(mesh.indices.size());
        }
        summary.mesh_count = static_cast<u32>(logical_meshes.size());
    }
    return result;
}

}
