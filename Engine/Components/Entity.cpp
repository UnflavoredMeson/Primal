// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Entity.h"

#include "../Core/Log.h"
#include "../EngineAPI/Actor.h"
#include "Transform.h"

#include <mutex>
#include <vector>

import primal.frame;

namespace primal::game_entity
{
namespace
{

// A queued create or remove, with copies of everything the caller pointed to.
struct Command
{
    EntityId remove_id{id::invalid_id}; // valid for a removal
    EntityId parent_child{id::invalid_id};
    EntityId parent{id::invalid_id};
    transform::KeepWorld keep{transform::KeepWorld::yes};
    transform::InitInfo transform{};
    created_callback on_created{nullptr};
    void *user_data{nullptr};
};

std::mutex command_mutex;
std::vector<Command> queued_commands;
// The batch process_queued_commands() runs; kept to reuse its memory.
std::vector<Command> running_commands;

auto owner_id(const EntityId id) -> actor::ActorId
{
    const actor::ActorOwner *const owner{world().get<actor::ActorOwner>(id)};
    return owner != nullptr ? owner->actor : actor::ActorId{id::invalid_id};
}

// Removes plain entities and those of `owner`; what belongs to another actor is detached.
auto remove_tree(const EntityId id, const actor::ActorId owner) -> void
{
    const std::span<const EntityId> child_span{transform::children_of(id)};
    const std::vector<EntityId> children{child_span.begin(), child_span.end()}; // the list changes meanwhile
    for (const EntityId child : children)
    {
        const actor::ActorId child_owner{owner_id(child)};
        if (id::is_valid(child_owner) && child_owner != owner)
        {
            static_cast<void>(transform::set_parent(child, EntityId{id::invalid_id}, transform::KeepWorld::yes));
        }
        else
        {
            remove_tree(child, owner);
        }
    }
    transform::remove(Entity{id}.transform());
    world().destroy(id);
}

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

    const EntityInfo info{
        .transform = &command.transform,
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
    if (id::is_valid(info.parent))
    {
        assert(is_alive(info.parent));
        if (!is_alive(info.parent) || !transform::set_parent(id, info.parent, transform::KeepWorld::no))
        {
            remove(id);
            return {};
        }
    }

    return Entity{id};
}

auto remove(const EntityId id) -> void
{
    assert(frame::structural_changes_allowed() && "Inside a frame, use game_entity::queue_remove().");
    assert(is_alive(id));
    if (!is_alive(id))
    {
        return;
    }
    if (id::is_valid(owner_id(id)))
    {
        log::error(
            log::Category::core,
            "Entity {} is an actor's: actor::destroy() or remove_part() removes it",
            id::id_type{id});
        assert(false && "An actor's entity goes with actor::destroy() or Actor::remove_part().");
        return;
    }
    remove_tree(id, actor::ActorId{id::invalid_id});
}

namespace detail
{

auto remove_owned(const EntityId id, const actor::ActorId owner) -> void
{
    assert(frame::structural_changes_allowed());
    assert(is_alive(id) && owner_id(id) == owner);
    remove_tree(id, owner);
}

}

auto queue_create(EntityInfo info, created_callback on_created, void *user_data) -> void
{
    assert(info.transform); // All game entities must have a transform component
    if (!info.transform)
    {
        return;
    }

    const std::scoped_lock lock{command_mutex};
    queued_commands.push_back(
        Command{
            .parent = info.parent,
            .transform = *info.transform,
            .on_created = on_created,
            .user_data = user_data,
        });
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
