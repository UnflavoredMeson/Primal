// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "SceneView.h"

#include "Components/Entity.h"
#include "EngineAPI/RenderComponents.h"
#include "PartComponents.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <tuple>

namespace primal::editor::model
{
namespace
{

// The components that show something. A camera only gets the viewport's lines, and an ambient light needs textures.
using shown_components =
    std::tuple<render::MeshRenderer, render::DirectionalLight, render::PointLight, render::SpotLight>;

// Calls function(T{}, index) for each of them.
template <class Function>
auto for_each_component(const Function &function) -> void
{
    u32 index{0};
    std::apply([&](const auto &...components) { (function(components, index++), ...); }, shown_components{});
}

template <class Function>
auto for_each_part(const Scene &scene, const Function &function) -> void
{
    for (const Actor &actor : scene.actors)
    {
        for (const Part &part : actor.parts)
        {
            function(actor, part);
        }
    }
}

auto set_transform(const game_entity::Entity entity, const Transform &transform) -> void
{
    entity.set_local_position(transform.position);
    entity.set_local_rotation(rotation_of(transform));
    entity.set_local_scale(transform.scale);
}

// Its components' values, on an entity that has none or the same ones.
auto set_components(
    const game_entity::Entity entity,
    const Actor &actor,
    const Part &part,
    const u32 components,
    const shown_meshes &meshes,
    const id::id_type material) -> void
{
    const ecs::entity_id id{entity.get_id()};
    for_each_component(
        [&]<class T>(const T &, const u32 index)
        {
            std::optional<T> value{(components & 1u << index) != 0 ? component_of<T>(actor, part) : std::nullopt};
            if (!value)
            {
                return;
            }
            if constexpr (std::is_same_v<T, render::MeshRenderer>)
            {
                if (const auto mesh{meshes.find(mesh_of(part))}; mesh != meshes.end() && id::is_valid(material))
                {
                    value->geometry = mesh->second.geometry;
                    value->material_count = std::min(mesh->second.submesh_count, render::max_mesh_materials);
                    std::ranges::fill_n(value->materials.begin(), value->material_count, material);
                }
            }
            if (T *const old{game_entity::world().write<T>(id)})
            {
                *old = *value;
                return;
            }
            game_entity::world().add(id, *value);
        });
}

}

SceneView::~SceneView()
{
    clear();
}

auto SceneView::clear() -> void
{
    for (const game_entity::Entity entity : _entities)
    {
        // Removing a parent removes its children.
        if (game_entity::is_alive(entity.get_id()))
        {
            game_entity::remove(entity.get_id());
        }
    }
    _entities.clear();
    _nodes.clear();
    _shown = {};
}

auto SceneView::entity_of(const Guid &part) const -> game_entity::Entity
{
    const auto node{std::ranges::find(_nodes, part, &Node::part)};
    return node != _nodes.end() ? _entities[static_cast<size_t>(node - _nodes.begin())] : game_entity::Entity{};
}

auto SceneView::entities_of(std::vector<Guid> parts) const -> std::vector<id::id_type>
{
    std::vector<id::id_type> entities;
    if (parts.empty())
    {
        return entities;
    }
    std::ranges::sort(parts);
    entities.reserve(parts.size());
    for (size_t i{0}; i < _nodes.size(); ++i)
    {
        if (std::ranges::binary_search(parts, _nodes[i].part))
        {
            entities.push_back(_entities[i].get_id());
        }
    }
    return entities;
}

auto SceneView::part_of(const id::id_type entity) const -> std::optional<Guid>
{
    const auto found{std::ranges::find(_entities, entity, [](const game_entity::Entity &e) { return e.get_id(); })};
    return found != _entities.end() ? std::optional{_nodes[static_cast<size_t>(found - _entities.begin())].part}
                                    : std::nullopt;
}

auto SceneView::nodes_of(const Scene &scene) -> std::vector<Node>
{
    std::vector<Node> nodes;
    for_each_part(
        scene,
        [&](const Actor &actor, const Part &part)
        {
            Node node{.part = part.guid, .parent = part.parent.is_valid() ? part.parent : actor.attached_to};
            if (is_enabled_in_scene(scene, actor, part))
            {
                for_each_component([&]<class T>(const T &, const u32 index)
                                   { node.components |= component_of<T>(actor, part) ? 1u << index : 0u; });
            }
            nodes.push_back(node);
        });
    return nodes;
}

auto SceneView::make_entities(const Scene &scene) -> void
{
    for_each_part(
        scene,
        [&](const Actor &actor, const Part &part)
        {
            transform::InitInfo info{};
            const game_entity::Entity entity{game_entity::create({.transform = &info})};
            set_transform(entity, part.transform);
            set_components(entity, actor, part, _nodes[_entities.size()].components, _meshes, _material);
            _entities.push_back(entity);
        });
    // Once all are there: a parent can come after its children.
    for (size_t i{0}; i < _nodes.size(); ++i)
    {
        if (const game_entity::Entity parent{entity_of(_nodes[i].parent)}; parent.is_valid())
        {
            game_entity::set_parent(_entities[i].get_id(), parent.get_id(), transform::KeepWorld::no);
        }
    }
}

auto SceneView::change_entities(const Scene &scene, const bool are_meshes_new) const -> void
{
    std::vector<const Part *> shown;
    for_each_part(_shown, [&](const Actor &, const Part &part) { shown.push_back(&part); });
    size_t i{0};
    for_each_part(
        scene,
        [&](const Actor &actor, const Part &part)
        {
            const Part &old{*shown[i]};
            if (old.transform != part.transform)
            {
                set_transform(_entities[i], part.transform);
            }
            if (are_meshes_new || old.components != part.components)
            {
                set_components(_entities[i], actor, part, _nodes[i].components, _meshes, _material);
            }
            ++i;
        });
}

auto SceneView::update(const Scene *const scene, const shown_meshes &meshes, const id::id_type material) -> void
{
    if (scene == nullptr)
    {
        clear();
        return;
    }
    const bool are_meshes_new{meshes != _meshes || material != _material};
    if (*scene == _shown && !are_meshes_new)
    {
        return;
    }
    _meshes = meshes;
    _material = material;
    if (std::vector<Node> nodes{nodes_of(*scene)}; nodes == _nodes)
    {
        change_entities(*scene, are_meshes_new);
    }
    else
    {
        clear();
        _nodes = std::move(nodes);
        make_entities(*scene);
    }
    _shown = *scene;
}

}
