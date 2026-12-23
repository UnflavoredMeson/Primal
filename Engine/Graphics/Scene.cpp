// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Scene.h"

#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/FrameTimings.h"
#include "Lights.h"
#include "Utilities/MathSimd.h"
#include "Utilities/Vector.h"

#include <cassert>
#include <chrono>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace primal::graphics::scene
{
namespace
{

// The backend render item of an entity with a render::MeshRenderer, and the component's value it was made from.
// Values are compared byte for byte: a difference in padding only costs a needless update.
struct Mesh
{
    id::id_type render_item{id::invalid_id}; // invalid while the component has nothing to draw
    render::MeshRenderer data{};
    u64 seen{0}; // the last pass that found the entity
};

struct State
{
    std::unordered_map<ecs::entity_id, Mesh> meshes;

    // The entities with a MeshRenderer, in the order they were found (the render items keep that order).
    utl::vector<ecs::entity_id> order;

    // The visible render items and their entities, in the same order (rebuilt when meshes change).
    utl::vector<id::id_type> visible_items;
    utl::vector<ecs::entity_id> visible_entities;
    bool items_changed{true};

    // The LOD thresholds of each surface of the frame (fill_frame_info()). Each surface keeps its own, so one
    // surface's camera does not overwrite another's.
    utl::vector<utl::vector<f32>> thresholds;

    u64 pass{0};
};

State state;

[[nodiscard]] auto same(const render::MeshRenderer &a, const render::MeshRenderer &b) -> bool
{
    // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison): on purpose; padding that differs costs an update only
    return std::memcmp(&a, &b, sizeof(render::MeshRenderer)) == 0;
}

[[nodiscard]] auto make_render_item(const ecs::entity_id entity, const render::MeshRenderer &mesh) -> id::id_type
{
    state.items_changed = true;
    if (!id::is_valid(mesh.geometry) || mesh.material_count == 0)
    {
        return id::invalid_id; // nothing to draw yet
    }
    return add_render_item(entity, mesh.geometry, mesh.material_count, mesh.materials.data());
}

auto release_render_item(const id::id_type item) -> void
{
    state.items_changed = true;
    if (id::is_valid(item))
    {
        remove_render_item(item);
    }
}

auto update_mesh(const ecs::entity_id entity, Mesh &mesh, const render::MeshRenderer &now) -> void
{
    // The component has nothing to draw: no render item is made for it.
    const bool has_nothing_to_draw{!id::is_valid(now.geometry) || now.material_count == 0};
    if (same(mesh.data, now) && (id::is_valid(mesh.render_item) || has_nothing_to_draw))
    {
        return; // nothing changed
    }
    const render::MeshRenderer &old{mesh.data};
    if (old.geometry != now.geometry || old.material_count != now.material_count || old.materials != now.materials ||
        !id::is_valid(mesh.render_item))
    {
        // The item is also made again when it is missing (the backend was not there yet).
        release_render_item(mesh.render_item);
        mesh.render_item = make_render_item(entity, now);
    }
    else if (old.visible != now.visible)
    {
        state.items_changed = true;
    }
    mesh.data = now;
}

// Every entity with a MeshRenderer is looked at; the render items of the entities that no longer have one (the
// component was removed or the entity died) are released.
auto prepare_meshes(ecs::World &world) -> void
{
    const u64 pass{state.pass};
    utl::vector<std::pair<ecs::entity_id, render::MeshRenderer>> added;

    world.each<const render::MeshRenderer>(
        [&added, pass](const ecs::entity_id entity, const render::MeshRenderer &now)
        {
            const auto it{state.meshes.find(entity)};
            if (it == state.meshes.end())
            {
                added.emplace_back(entity, now);
                return;
            }
            update_mesh(entity, it->second, now);
            it->second.seen = pass;
        });

    // The entities that were not seen in this pass lost their MeshRenderer or died: their items go.
    for (auto it{state.meshes.begin()}; it != state.meshes.end();)
    {
        if (it->second.seen == pass)
        {
            ++it;
            continue;
        }
        release_render_item(it->second.render_item);
        const ecs::entity_id entity{it->first};
        it = state.meshes.erase(it);
        for (u64 i{0}; i < state.order.size(); ++i)
        {
            if (state.order[i] == entity)
            {
                state.order.erase(i);
                break;
            }
        }
    }

    for (const auto &[entity, now] : added)
    {
        state.meshes.emplace(entity, Mesh{.render_item = make_render_item(entity, now), .data = now, .seen = pass});
        state.order.push_back(entity);
    }
}

auto update_visible_items() -> void
{
    state.visible_items.clear();
    state.visible_entities.clear();
    for (const ecs::entity_id entity : state.order)
    {
        const auto it{state.meshes.find(entity)};
        if (it == state.meshes.end())
        {
            continue;
        }
        const Mesh &mesh{it->second};
        if (mesh.data.visible && id::is_valid(mesh.render_item))
        {
            state.visible_items.push_back(mesh.render_item);
            state.visible_entities.push_back(entity);
        }
    }
    state.items_changed = false;
}

}

auto prepare() -> void
{
    const frame_clock::time_point start{frame_clock::now()};

    ecs::World &world{game_entity::world()};
    ++state.pass;

    prepare_meshes(world);
    if (state.items_changed)
    {
        update_visible_items();
    }
    light::rebuild();

    report_scene_prepare(ms_since(start));
}

auto release() -> void
{
    for (const auto &[entity, mesh] : state.meshes)
    {
        if (id::is_valid(mesh.render_item))
        {
            remove_render_item(mesh.render_item);
        }
    }
    state = {};
}

auto stats() -> Stats
{
    return {
        .render_items = static_cast<u32>(state.meshes.size()),
        .visible_render_items = static_cast<u32>(state.visible_items.size()),
        .lights = light::light_count(),
        .light_sets = light::light_set_count(),
    };
}

auto fill_frame_info(FrameInfo &info, const u32 surface_index) -> void
{
    if (surface_index >= state.thresholds.size())
    {
        state.thresholds.resize(surface_index + 1);
    }
    utl::vector<f32> &thresholds{state.thresholds[surface_index]};

    const u32 count{static_cast<u32>(state.visible_items.size())};
    thresholds.resize(count);

    // The LOD of each mesh comes from its distance to the camera.
    const game_entity::EntityId camera{info.camera_entity};
    if (!id::is_valid(camera) || !game_entity::is_alive(camera))
    {
        // No camera: nothing is drawn.
        info.render_item_ids = nullptr;
        info.thresholds = nullptr;
        info.render_item_count = 0;
        return;
    }

    const math::vec camera_position{math::load(game_entity::Entity{camera}.position())};
    for (u32 i{0}; i < count; ++i)
    {
        const math::v3 position{game_entity::Entity{game_entity::EntityId{state.visible_entities[i]}}.position()};
        math::store(thresholds[i], math::length_est3(camera_position - math::load(position)));
    }

    info.render_item_ids = state.visible_items.data();
    info.thresholds = thresholds.data();
    info.render_item_count = count;
}

auto render_item_of(const id::id_type entity) -> id::id_type
{
    const auto it{state.meshes.find(entity)};
    return it != state.meshes.end() ? it->second.render_item : id::invalid_id;
}

}
