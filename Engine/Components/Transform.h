// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../ECS/Ecs.h"
#include "ComponentsCommon.h"

#include <span>

namespace primal::transform
{

struct Position
{
    math::v3 value{};
};

struct Rotation
{
    math::v4 value{};
};

struct Scale
{
    math::v3 value{};
};

struct LocalFrame
{
    math::v3 right{.x = 1.f, .y = 0.f, .z = 0.f};
    math::v3 up{.x = 0.f, .y = 1.f, .z = 0.f};
    math::v3 front{.x = 0.f, .y = 0.f, .z = 1.f};
};

struct LocalToWorld
{
    math::m4x4 value{};
};

struct WorldToLocal
{
    math::m4x4 value{};
};

struct Parent
{
    game_entity::Entity entity;
};

struct HierarchyDepth
{
    u16 depth{1};
};

struct ComponentFlags
{
    enum Flags : u32
    {
        rotation = 0x01,
        position = 0x02,
        scale = 0x04,
        all = rotation | position | scale,
        local_rotation = 0x08,
        local_position = 0x10,
        local_scale = 0x20,
    };
};

struct ComponentCache
{
    math::v4 rotation;
    math::v3 position;
    math::v3 scale;
    TransformId id;
    u32 flags;
};

PRIMAL_API auto create(InitInfo info) -> Component;
PRIMAL_API auto remove(Component c) -> void;

PRIMAL_API auto get_transform_matrices(const game_entity::EntityId id, math::m4x4 &world, math::m4x4 &inverse_world)
    -> void;
PRIMAL_API auto get_updated_components_flags(const game_entity::EntityId *const ids, const u32 count, u8 *const flags)
    -> void;
PRIMAL_API auto apply(const ComponentCache &change) -> void;
PRIMAL_API auto update(const ComponentCache *const cache, const u32 count) -> void;
PRIMAL_API auto set_parent(game_entity::EntityId child, game_entity::EntityId parent, KeepWorld keep) -> bool;
[[nodiscard]] PRIMAL_API auto parent_of(game_entity::EntityId id) -> game_entity::EntityId;
[[nodiscard]] PRIMAL_API auto children_of(game_entity::EntityId id) -> std::span<const game_entity::EntityId>;
PRIMAL_API auto register_systems(ecs::World &world, u32 roots_group, u32 derived_group) -> void;
PRIMAL_API auto update_matrices() -> void;
}
