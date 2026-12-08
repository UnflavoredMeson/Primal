// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Entity.h"

#include "Geometry.h"
#include "Script.h"
#include "Transform.h"

#include <mutex>
#include <vector>

import primal.frame;

namespace primal::game_entity
{
namespace
{

utl::vector<script::Component> scripts;
utl::vector<geometry::Component> geometries;

// A queued create or remove, with copies of everything the caller pointed to.
struct Command
{
    EntityId remove_id{id::invalid_id}; // valid for a removal
    EntityId parent_child{id::invalid_id};
    EntityId parent{id::invalid_id};
    transform::KeepWorld keep{transform::KeepWorld::yes};
    transform::InitInfo transform{};
    script::InitInfo script{};
    geometry::InitInfo geometry{};
    bool has_geometry{false};
    std::vector<id::id_type> material_ids;
    created_callback on_created{nullptr};
    void *user_data{nullptr};
};

std::mutex command_mutex;
std::vector<Command> queued_commands;
// The batch process_queued_commands() runs; kept to reuse its memory.
std::vector<Command> running_commands;

auto run_command(Command &command) -> void
{
    if (id::is_valid(command.parent_child))
    {
        if (is_alive(command.parent_child) && (!id::is_valid(command.parent) || is_alive(command.parent)))
        {
            static_cast<void>(game_entity::set_parent(command.parent_child, command.parent, command.keep));
        }
        return;
    }
    if (id::is_valid(command.remove_id))
    {
        if (is_alive(command.remove_id))
        {
            remove(command.remove_id);
        }
        return;
    }

    if (command.has_geometry)
    {
        command.geometry.material_ids = command.material_ids.empty() ? nullptr : command.material_ids.data();
    }
    const EntityInfo info{
        .transform = &command.transform,
        .script = command.script.script_creator ? &command.script : nullptr,
        .geometry = command.has_geometry ? &command.geometry : nullptr,
        .parent = command.parent,
    };
    const Entity entity{create(info)};
    if (command.on_created)
    {
        command.on_created(entity, command.user_data);
    }
}

}

auto world() -> ecs::World &
{
    static ecs::World game_world{};
    static const bool systems_registered{[]
                                         {
                                             transform::register_systems(
                                                 game_world,
                                                 std::to_underlying(SystemGroup::transform_update),
                                                 std::to_underlying(SystemGroup::transform_derived));
                                             return true;
                                         }()};
    static_cast<void>(systems_registered);
    return game_world;
}

auto create(const EntityInfo info) -> Entity
{
    assert(frame::structural_changes_allowed() && "Inside a frame, use game_entity::queue_create().");
    assert(info.transform); // All game entities must have a transform component
    if (!info.transform)
    {
        return {};
    }

    const transform::Component transform_component{transform::create(*info.transform)};
    if (!transform_component.is_valid())
    {
        return {};
    }
    const EntityId id{transform_component.get_id()};
    const id::id_type index{id::index(id)};
    assert(index <= scripts.size());
    if (index > scripts.size())
    {
        transform::remove(transform_component);
        world().destroy(id);
        return {};
    }
    if (index == scripts.size())
    {
        // NOTE: we don't call resize(), so the number of memory allocations stays low
        scripts.emplace_back();
        geometries.emplace_back();
    }
    else
    {
        assert(!scripts[index].is_valid());
        assert(!geometries[index].is_valid());
    }

    const Entity new_entity{id};
    if (id::is_valid(info.parent))
    {
        assert(is_alive(info.parent));
        if (!is_alive(info.parent) || !transform::set_parent(id, info.parent, transform::KeepWorld::no))
        {
            remove(id);
            return {};
        }
    }

    // Create script component
    if (info.script && info.script->script_creator)
    {
        assert(!scripts[index].is_valid());
        scripts[index] = script::create(*info.script, new_entity);
        assert(scripts[index].is_valid());
    }

    // Create geometry component
    if (info.geometry)
    {
        assert(!geometries[index].is_valid());
        geometries[index] = geometry::create(*info.geometry, new_entity);
        assert(geometries[index].is_valid());
    }

    return new_entity;
}

auto remove(const EntityId id) -> void
{
    assert(frame::structural_changes_allowed() && "Inside a frame, use game_entity::queue_remove().");
    const id::id_type index{id::index(id)};
    assert(is_alive(id));
    if (!is_alive(id))
    {
        return;
    }

    const std::span<const EntityId> child_span{transform::children_of(id)};
    const std::vector<EntityId> child_ids{child_span.begin(), child_span.end()};
    for (const EntityId child : child_ids)
    {
        remove(child);
    }

    if (geometries[index].is_valid())
    {
        geometry::remove(geometries[index]);
        geometries[index] = {};
    }

    if (scripts[index].is_valid())
    {
        script::remove(scripts[index]);
        scripts[index] = {};
    }

    transform::remove(Entity{id}.transform());

    world().destroy(id);
}

auto update_component(const EntityId id, const EntityInfo info, const ComponentType::Type type) -> bool
{
    assert(frame::structural_changes_allowed() && "Components can't be replaced inside a frame.");
    assert(is_alive(id) && type != ComponentType::Type::transform);
    if (type == ComponentType::Type::transform)
    {
        return false;
    }
    const Entity entity{id};
    const id::id_type index{id::index(id)};

    if (type == ComponentType::Type::script)
    {
        if (scripts[index].is_valid())
        {
            script::remove(scripts[index]);
            scripts[index] = {};
        }

        if (info.script && info.script->script_creator)
        {
            const script::Component new_script{script::create(*info.script, entity)};
            assert(new_script.is_valid());

            if (new_script.is_valid())
            {
                scripts[index] = new_script;
                return true;
            }
        }
    }
    else if (type == ComponentType::Type::geometry)
    {
        if (geometries[index].is_valid())
        {
            geometry::remove(geometries[index]);
            geometries[index] = {};
        }

        if (info.geometry)
        {
            const geometry::Component new_geometry{geometry::create(*info.geometry, entity)};
            assert(new_geometry.is_valid());

            if (new_geometry.is_valid())
            {
                geometries[index] = new_geometry;
                return true;
            }
        }
    }

    return false;
}

auto queue_create(EntityInfo info, created_callback on_created, void *user_data) -> void
{
    assert(info.transform); // All game entities must have a transform component
    if (!info.transform)
    {
        return;
    }

    Command command{
        .parent = info.parent,
        .transform = *info.transform,
        .script = info.script ? *info.script : script::InitInfo{},
        .on_created = on_created,
        .user_data = user_data,
    };
    if (info.geometry)
    {
        command.geometry = *info.geometry;
        command.has_geometry = true;
        if (info.geometry->material_ids && info.geometry->material_count)
        {
            command.material_ids.assign(
                info.geometry->material_ids, info.geometry->material_ids + info.geometry->material_count);
        }
    }

    const std::scoped_lock lock{command_mutex};
    queued_commands.push_back(std::move(command));
}

auto queue_remove(EntityId id) -> void
{
    assert(id::is_valid(id));
    const std::scoped_lock lock{command_mutex};
    queued_commands.push_back({.remove_id = id});
}

auto set_parent(const EntityId child, const EntityId parent, const transform::KeepWorld keep) -> bool
{
    assert(frame::structural_changes_allowed());
    if (!is_alive(child) || (id::is_valid(parent) && !is_alive(parent)))
    {
        return false;
    }
    return transform::set_parent(child, parent, keep);
}

auto queue_set_parent(const EntityId child, const EntityId parent, const transform::KeepWorld keep) -> void
{
    assert(id::is_valid(child));
    const std::scoped_lock lock{command_mutex};
    queued_commands.push_back({.parent_child = child, .parent = parent, .keep = keep});
}

auto process_queued_commands() -> void
{
    assert(frame::structural_changes_allowed());
    assert(running_commands.empty() && "process_queued_commands() was called from a command.");
    {
        const std::scoped_lock lock{command_mutex};
        running_commands.swap(queued_commands);
    }
    for (Command &command : running_commands)
    {
        run_command(command);
    }
    running_commands.clear();
}

auto is_alive(const EntityId id) -> bool
{
    return id::is_valid(id) && world().is_alive(id) && world().has<transform::Position>(id);
}

auto Entity::transform() const -> transform::Component
{
    assert(is_alive(_id));
    return transform::Component{transform::TransformId{_id}};
}

auto Entity::parent() const -> Entity
{
    assert(is_alive(_id));
    return Entity{transform::parent_of(_id)};
}

auto Entity::children() const -> std::span<const EntityId>
{
    assert(is_alive(_id));
    return transform::children_of(_id);
}

auto Entity::script() const -> script::Component
{
    assert(is_alive(_id));
    return scripts[id::index(_id)];
}

auto Entity::geometry() const -> geometry::Component
{
    assert(is_alive(_id));
    return geometries[id::index(_id)];
}

auto Entity::set_position(const math::v3 position) const -> void
{
    transform::apply(
        transform::ComponentCache{
            .position = position, .id = transform().get_id(), .flags = transform::ComponentFlags::position});
}

auto Entity::set_rotation(const math::v4 rotation_quaternion) const -> void
{
    transform::apply(
        transform::ComponentCache{
            .rotation = rotation_quaternion, .id = transform().get_id(), .flags = transform::ComponentFlags::rotation});
}

auto Entity::set_scale(const math::v3 scale) const -> void
{
    transform::apply(
        transform::ComponentCache{
            .scale = scale, .id = transform().get_id(), .flags = transform::ComponentFlags::scale});
}

auto Entity::set_local_position(const math::v3 position) const -> void
{
    transform::apply(
        transform::ComponentCache{
            .position = position,
            .id = transform().get_id(),
            .flags = transform::ComponentFlags::position | transform::ComponentFlags::local_position});
}

auto Entity::set_local_rotation(const math::v4 rotation_quaternion) const -> void
{
    transform::apply(
        transform::ComponentCache{
            .rotation = rotation_quaternion,
            .id = transform().get_id(),
            .flags = transform::ComponentFlags::rotation | transform::ComponentFlags::local_rotation});
}

auto Entity::set_local_scale(const math::v3 scale) const -> void
{
    transform::apply(
        transform::ComponentCache{
            .scale = scale,
            .id = transform().get_id(),
            .flags = transform::ComponentFlags::scale | transform::ComponentFlags::local_scale});
}

}
