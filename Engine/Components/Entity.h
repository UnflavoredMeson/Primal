// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../ECS/Ecs.h"
#include "ComponentsCommon.h"

namespace primal
{

struct ComponentType
{
    enum class Type : u32
    {
        transform,
        script,
        geometry,

        count
    };
};

#define INIT_INFO(component)                                                                                           \
    namespace component                                                                                                \
    {                                                                                                                  \
    struct InitInfo;                                                                                                   \
    }

INIT_INFO(script);

INIT_INFO(geometry);

#undef INIT_INFO

namespace game_entity
{

// ECS entities from this world are removed only through remove() or queue_remove(); direct World::destroy() bypasses
// hierarchy, script, and geometry bookkeeping.
[[nodiscard]] PRIMAL_API auto world() -> ecs::World &;

struct EntityInfo
{
    transform::InitInfo *transform{nullptr};
    script::InitInfo *script{nullptr};
    geometry::InitInfo *geometry{nullptr};
    EntityId parent{id::invalid_id};
};

enum class SystemGroup : u32
{
    game_update,
    transform_update,
    transform_derived,
};

// Immediate: only between frames or at the sync point (frame::structural_changes_allowed(); asserted in Debug).
// The frame thread's own code (game setup, the editor, tools) uses these.
PRIMAL_API auto create(const EntityInfo info) -> Entity;
PRIMAL_API auto remove(const EntityId id) -> void;
PRIMAL_API auto set_parent(EntityId child, EntityId parent, transform::KeepWorld keep = transform::KeepWorld::yes)
    -> bool;
PRIMAL_API auto queue_set_parent(EntityId child, EntityId parent, transform::KeepWorld keep = transform::KeepWorld::yes)
    -> void;
PRIMAL_API auto update_component(const EntityId id, const EntityInfo info, const ComponentType::Type type) -> bool;
PRIMAL_API auto is_alive(const EntityId id) -> bool;

// Called on the frame thread when a queued entity has been created. user_data is what was passed to queue_create().
using created_callback = void (*)(Entity entity, void *user_data);

// Deferred: from any thread at any time (scripts, jobs). The entity is created or removed at the next sync point
// (phase 2 of frame::run()), in the order the commands were queued. queue_create() copies the init infos, also the
// geometry's material ids. An entity that is already gone when its removal runs is skipped.
PRIMAL_API auto queue_create(EntityInfo info, created_callback on_created = nullptr, void *user_data = nullptr) -> void;

PRIMAL_API auto queue_remove(EntityId id) -> void;

// The sync point: runs the queued commands. A command that queues more (a callback) runs at the next sync point.
auto process_queued_commands() -> void;
}
}
