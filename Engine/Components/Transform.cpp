// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Transform.h"

#include "../Core/Log.h"
#include "../ECS/Ecs.h"
#include "Entity.h"
#include "Utilities/MathSimd.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

import primal.jobs;

namespace primal::transform
{
namespace
{

using game_entity::EntityId;

struct Hierarchy
{
    std::vector<std::vector<EntityId>> children;
    std::vector<ecs::entity_id> sorted;
    std::vector<u32> level_ends;
    std::vector<u8> world_changed;
    u32 updated_version{0};
    bool changed{false};
};

auto hierarchy() -> Hierarchy &
{
    static Hierarchy instance;
    return instance;
}

auto game_world() -> ecs::World &
{
    return game_entity::world();
}

auto entity_of(const TransformId id) -> ecs::entity_id
{
    return ecs::entity_id{id::id_type{id}};
}

auto parent_entity(const ecs::World &world, const ecs::entity_id entity) -> ecs::entity_id
{
    const Parent *const parent{world.get<Parent>(entity)};
    return parent != nullptr ? ecs::entity_id{parent->entity.get_id()} : ecs::entity_id{id::invalid_id};
}

auto local_matrix(const Position &position, const Rotation &rotation, const Scale &scale) -> math::mat
{
    return math::affine_transform(
        math::load(scale.value), math::quat_identity(), math::load(rotation.value), math::load(position.value));
}

auto local_matrix(const ecs::World &world, const ecs::entity_id entity) -> math::mat
{
    return local_matrix(*world.get<Position>(entity), *world.get<Rotation>(entity), *world.get<Scale>(entity));
}

auto local_frame_of(const math::m4x4 &to_world) -> LocalFrame
{
    LocalFrame frame{};
    math::store(
        frame.right, math::normalize3(math::load(math::v3{.x = to_world._11, .y = to_world._12, .z = to_world._13})));
    math::store(
        frame.up, math::normalize3(math::load(math::v3{.x = to_world._21, .y = to_world._22, .z = to_world._23})));
    math::store(
        frame.front, math::normalize3(math::load(math::v3{.x = to_world._31, .y = to_world._32, .z = to_world._33})));
    return frame;
}

auto inverse_of(const math::m4x4 &to_world) -> math::mat
{
    math::mat world{math::load(to_world)};
    math::set_row(world, 3, math::vec_set(0.f, 0.f, 0.f, 1.f));
    return math::inverse(world);
}

auto inputs_unchanged(const ecs::World &world, ecs::entity_id entity) -> bool
{
    const u32 since{hierarchy().updated_version};
    while (id::is_valid(entity))
    {
        if (world.component_version<Position>(entity) > since || world.component_version<Rotation>(entity) > since ||
            world.component_version<Scale>(entity) > since || world.component_version<Parent>(entity) > since)
        {
            return false;
        }
        entity = parent_entity(world, entity);
    }
    return true;
}

auto current_world(const ecs::World &world, const ecs::entity_id entity) -> math::mat
{
    if (inputs_unchanged(world, entity))
    {
        return math::load(world.get<LocalToWorld>(entity)->value);
    }
    const math::mat local{local_matrix(world, entity)};
    const ecs::entity_id parent{parent_entity(world, entity)};
    return id::is_valid(parent) ? math::mul(local, current_world(world, parent)) : local;
}

auto current_world_stored(const ecs::World &world, const ecs::entity_id entity) -> math::m4x4
{
    math::m4x4 result{};
    math::store(result, current_world(world, entity));
    return result;
}

auto local_frame_of(const ecs::World &world, const ecs::entity_id entity) -> LocalFrame
{
    return inputs_unchanged(world, entity) ? *world.get<LocalFrame>(entity)
                                           : local_frame_of(current_world_stored(world, entity));
}

auto depth_of(const ecs::World &world, const ecs::entity_id entity) -> u16
{
    const HierarchyDepth *const depth{world.get<HierarchyDepth>(entity)};
    return depth != nullptr ? depth->depth : u16{0};
}

auto children_list(const ecs::entity_id entity) -> std::vector<EntityId> &
{
    std::vector<std::vector<EntityId>> &children{hierarchy().children};
    const id::id_type index{id::index(entity)};
    if (index >= children.size())
    {
        children.resize(index + 1);
    }
    return children[index];
}

auto update_depths(ecs::World &world, const ecs::entity_id entity, const u16 depth) -> void
{
    for (const EntityId child : children_list(entity))
    {
        const ecs::entity_id child_entity{child};
        world.write<HierarchyDepth>(child_entity)->depth = static_cast<u16>(depth + 1);
        update_depths(world, child_entity, static_cast<u16>(depth + 1));
    }
}

auto set_values_from_world(
    ecs::World &world,
    const ecs::entity_id entity,
    const math::mat to_world,
    const math::mat parent_world) -> void
{
    math::vec scale{};
    math::vec rotation{};
    math::vec translation{};
    if (!math::decompose(math::mul(to_world, math::inverse(parent_world)), scale, rotation, translation))
    {
        log::warning(log::Category::core, "Entity {}: its transform can't be kept under the new parent", entity);
        world.mark_written<Position>(entity);
        return;
    }
    math::store(world.write<Position>(entity)->value, translation);
    math::store(world.write<Rotation>(entity)->value, rotation);
    math::store(world.write<Scale>(entity)->value, scale);
}

auto rebuild_sorted_children(ecs::World &world) -> void
{
    Hierarchy &h{hierarchy()};
    std::vector<std::pair<u16, ecs::entity_id>> items;
    world.each<const HierarchyDepth>([&items](const ecs::entity_id entity, const HierarchyDepth &depth)
                                     { items.emplace_back(depth.depth, entity); });
    std::stable_sort(
        items.begin(), items.end(), [](const auto &left, const auto &right) { return left.first < right.first; });

    h.sorted.clear();
    h.level_ends.clear();
    id::id_type highest{0};
    for (const auto &[depth, entity] : items)
    {
        while (h.level_ends.size() < depth)
        {
            h.level_ends.push_back(static_cast<u32>(h.sorted.size()));
        }
        h.level_ends.back() = static_cast<u32>(h.sorted.size() + 1);
        h.sorted.push_back(entity);
        highest = std::max(highest, id::index(entity));
    }
    h.world_changed.assign(h.sorted.empty() ? 0 : highest + 1, 0);
    h.changed = false;
}

auto update_children(ecs::World &world) -> void
{
    Hierarchy &h{hierarchy()};
    if (h.changed)
    {
        rebuild_sorted_children(world);
    }
    if (h.sorted.empty())
    {
        return;
    }
    const u32 since{h.updated_version};
    u32 begin{0};
    for (const u32 end : h.level_ends)
    {
        jobs::parallel_for(
            end - begin,
            128,
            [&world, &h, begin, since](const u32 first, const u32 last)
            {
                for (u32 i{begin + first}; i < begin + last; ++i)
                {
                    const ecs::entity_id child{h.sorted[i]};
                    const ecs::entity_id parent{parent_entity(world, child)};
                    const bool parent_changed{
                        world.has<Parent>(parent) ? h.world_changed[id::index(parent)] != 0
                                                  : world.component_version<LocalToWorld>(parent) > since};
                    const bool own_changed{
                        world.component_version<Position>(child) > since ||
                        world.component_version<Rotation>(child) > since ||
                        world.component_version<Scale>(child) > since ||
                        world.component_version<Parent>(child) > since};
                    if (!parent_changed && !own_changed)
                    {
                        continue;
                    }
                    const math::mat to_world{
                        math::mul(local_matrix(world, child), math::load(world.get<LocalToWorld>(parent)->value))};
                    math::store(world.write_unmarked<LocalToWorld>(child)->value, to_world);
                    h.world_changed[id::index(child)] = 1;
                }
            });
        for (u32 i{begin}; i < end; ++i)
        {
            const ecs::entity_id child{h.sorted[i]};
            if (h.world_changed[id::index(child)] != 0)
            {
                world.mark_written<LocalToWorld>(child);
            }
        }
        begin = end;
    }
    std::fill(h.world_changed.begin(), h.world_changed.end(), u8{0});
}

}

auto create(const InitInfo info) -> Component
{
    const Position position{math::v3{.x = info.position[0], .y = info.position[1], .z = info.position[2]}};
    const Rotation rotation{
        math::v4{.x = info.rotation[0], .y = info.rotation[1], .z = info.rotation[2], .w = info.rotation[3]}};
    const Scale scale{math::v3{.x = info.scale[0], .y = info.scale[1], .z = info.scale[2]}};
    LocalToWorld to_world{};
    math::store(to_world.value, local_matrix(position, rotation, scale));
    WorldToLocal to_local{};
    math::store(to_local.value, inverse_of(to_world.value));

    const ecs::entity_id entity{
        game_world().create(position, rotation, scale, local_frame_of(to_world.value), to_world, to_local)};
    return Component{TransformId{entity}};
}

auto remove(const Component component) -> void
{
    assert(component.is_valid());
    const ecs::World &world{game_world()};
    const ecs::entity_id entity{entity_of(component.get_id())};
    assert(children_list(entity).empty());
    if (const ecs::entity_id parent{parent_entity(world, entity)}; id::is_valid(parent))
    {
        std::erase(children_list(parent), EntityId{entity});
        hierarchy().changed = true;
    }
}

auto set_parent(const EntityId child_id, const EntityId parent_id, const KeepWorld keep) -> bool
{
    ecs::World &world{game_world()};
    const ecs::entity_id child{child_id};
    const ecs::entity_id parent{parent_id};
    assert(world.is_alive(child));
    assert(!id::is_valid(parent) || world.is_alive(parent));

    for (ecs::entity_id ancestor{parent}; id::is_valid(ancestor); ancestor = parent_entity(world, ancestor))
    {
        if (ancestor == child)
        {
            log::error(
                log::Category::core,
                "Entity {} can't be the parent of {}: it is that entity or one of its children",
                parent,
                child);
            return false;
        }
    }
    const ecs::entity_id old_parent{parent_entity(world, child)};
    if (old_parent == parent)
    {
        return true;
    }

    const math::mat to_world{keep == KeepWorld::yes ? current_world(world, child) : math::mat_identity()};
    if (id::is_valid(old_parent))
    {
        std::erase(children_list(old_parent), EntityId{child});
    }
    u16 depth{0};
    if (id::is_valid(parent))
    {
        children_list(parent).emplace_back(child);
        depth = static_cast<u16>(depth_of(world, parent) + 1);
        world.add(child, Parent{.entity = game_entity::Entity{EntityId{parent}}});
        world.add(child, HierarchyDepth{.depth = depth});
    }
    else
    {
        world.remove<Parent>(child);
        world.remove<HierarchyDepth>(child);
    }
    update_depths(world, child, depth);

    if (keep == KeepWorld::yes)
    {
        set_values_from_world(
            world, child, to_world, id::is_valid(parent) ? current_world(world, parent) : math::mat_identity());
    }
    else
    {
        world.mark_written<Position>(child);
    }
    hierarchy().changed = true;
    return true;
}

auto parent_of(const EntityId id) -> EntityId
{
    return EntityId{parent_entity(game_world(), ecs::entity_id{id})};
}

auto children_of(const EntityId id) -> std::span<const EntityId>
{
    return children_list(ecs::entity_id{id});
}

auto get_transform_matrices(const game_entity::EntityId id, math::m4x4 &world, math::m4x4 &inverse_world) -> void
{
    const ecs::World &w{game_world()};
    const ecs::entity_id entity{id};
    assert(w.is_alive(entity));
    if (inputs_unchanged(w, entity))
    {
        world = w.get<LocalToWorld>(entity)->value;
        inverse_world = w.get<WorldToLocal>(entity)->value;
        return;
    }
    world = current_world_stored(w, entity);
    math::store(inverse_world, inverse_of(world));
}

auto update_matrices() -> void
{
    ecs::World &world{game_world()};
    world.run_systems(std::to_underlying(game_entity::SystemGroup::transform_update));
    update_children(world);
    world.run_systems(std::to_underlying(game_entity::SystemGroup::transform_derived));
    hierarchy().updated_version = world.version();
    world.advance_version();
}

auto get_updated_components_flags(const game_entity::EntityId *const ids, const u32 count, u8 *const flags) -> void
{
    assert(ids && count && flags);
    const ecs::World &world{game_world()};
    const u32 frame{world.frame_version()};
    for (u32 i{0}; i < count; ++i)
    {
        const ecs::entity_id entity{ids[i]};
        assert(world.is_alive(entity));
        const bool moved_with_parent{
            world.has<Parent>(entity) && world.component_version<LocalToWorld>(entity) >= frame};
        flags[i] = static_cast<u8>(
            moved_with_parent
                ? ComponentFlags::all
                : (world.component_version<Rotation>(entity) >= frame ? ComponentFlags::rotation : 0u) |
                      (world.component_version<Position>(entity) >= frame ? ComponentFlags::position : 0u) |
                      (world.component_version<Scale>(entity) >= frame ? ComponentFlags::scale : 0u));
    }
}

auto apply(const ComponentCache &change) -> void
{
    assert(Component{change.id}.is_valid());
    ecs::World &world{game_world()};
    const ecs::entity_id entity{entity_of(change.id)};
    if (!world.is_alive(entity))
    {
        return;
    }
    const ecs::entity_id parent{parent_entity(world, entity)};
    const bool world_rotation{
        (change.flags & ComponentFlags::rotation) && !(change.flags & ComponentFlags::local_rotation)};
    const bool world_position{
        (change.flags & ComponentFlags::position) && !(change.flags & ComponentFlags::local_position)};
    const bool world_scale{(change.flags & ComponentFlags::scale) && !(change.flags & ComponentFlags::local_scale)};

    math::vec parent_scale{math::vec_replicate(1.f)};
    math::vec parent_rotation{math::quat_identity()};
    math::mat parent_to_local{math::mat_identity()};
    const bool convert{id::is_valid(parent) && (world_rotation || world_position || world_scale)};
    if (convert)
    {
        const math::mat parent_world{current_world(world, parent)};
        math::vec translation{};
        if (!math::decompose(parent_world, parent_scale, parent_rotation, translation))
        {
            parent_scale = math::vec_replicate(1.f);
            parent_rotation = math::quat_identity();
        }
        parent_to_local = math::inverse(parent_world);
    }

    if (change.flags & ComponentFlags::rotation)
    {
        if (Rotation *const rotation{world.write<Rotation>(entity)}; rotation != nullptr)
        {
            rotation->value = change.rotation;
            if (world_rotation && convert)
            {
                math::store(
                    rotation->value, math::quat_mul(math::load(change.rotation), math::quat_inverse(parent_rotation)));
            }
        }
    }
    if (change.flags & ComponentFlags::position)
    {
        if (Position *const position{world.write<Position>(entity)}; position != nullptr)
        {
            position->value = change.position;
            if (world_position && convert)
            {
                math::store(position->value, math::transform3(math::load(change.position), parent_to_local));
            }
        }
    }
    if (change.flags & ComponentFlags::scale)
    {
        if (Scale *const scale{world.write<Scale>(entity)}; scale != nullptr)
        {
            scale->value = change.scale;
            if (world_scale && convert)
            {
                math::store(scale->value, math::load(change.scale) / parent_scale);
            }
        }
    }
}

auto update(const ComponentCache *const cache, const u32 count) -> void
{
    assert(cache && count);
    ecs::World &world{game_world()};
    std::vector<u32> order(count);
    for (u32 i{0}; i < count; ++i)
    {
        order[i] = i;
    }
    std::stable_sort(
        order.begin(),
        order.end(),
        [&world, cache](const u32 left, const u32 right)
        { return depth_of(world, entity_of(cache[left].id)) < depth_of(world, entity_of(cache[right].id)); });
    for (const u32 i : order)
    {
        apply(cache[i]);
    }
}

auto register_systems(ecs::World &world, const u32 roots_group, const u32 derived_group) -> void
{
    world.add_system<const Position, const Rotation, const Scale, LocalToWorld>(
        "transform: world matrices of roots",
        roots_group,
        [](const ecs::ChunkView &chunk)
        {
            if (!chunk.changed<Position>() && !chunk.changed<Rotation>() && !chunk.changed<Scale>())
            {
                return;
            }
            const Position *const positions{chunk.read<Position>()};
            const Rotation *const rotations{chunk.read<Rotation>()};
            const Scale *const scales{chunk.read<Scale>()};
            LocalToWorld *const to_world{chunk.write<LocalToWorld>()};
            for (u32 i{0}; i < chunk.count(); ++i)
            {
                math::store(to_world[i].value, local_matrix(positions[i], rotations[i], scales[i]));
            }
        },
        ecs::component_mask<Parent>());
    world.add_system<const LocalToWorld, LocalFrame>(
        "transform: local frames",
        derived_group,
        [](const ecs::ChunkView &chunk)
        {
            if (!chunk.changed<LocalToWorld>())
            {
                return;
            }
            const LocalToWorld *const to_world{chunk.read<LocalToWorld>()};
            LocalFrame *const frames{chunk.write<LocalFrame>()};
            for (u32 i{0}; i < chunk.count(); ++i)
            {
                frames[i] = local_frame_of(to_world[i].value);
            }
        });
    world.add_system<const LocalToWorld, WorldToLocal>(
        "transform: inverse world matrices",
        derived_group,
        [](const ecs::ChunkView &chunk)
        {
            if (!chunk.changed<LocalToWorld>())
            {
                return;
            }
            const LocalToWorld *const to_world{chunk.read<LocalToWorld>()};
            WorldToLocal *const to_local{chunk.write<WorldToLocal>()};
            for (u32 i{0}; i < chunk.count(); ++i)
            {
                math::store(to_local[i].value, inverse_of(to_world[i].value));
            }
        });
}

auto Component::rotation() const -> math::v4
{
    assert(is_valid());
    const ecs::World &world{game_world()};
    const ecs::entity_id entity{entity_of(_id)};
    if (!world.has<Parent>(entity))
    {
        return world.get<Rotation>(entity)->value;
    }
    math::vec scale{};
    math::vec rotation{};
    math::vec translation{};
    static_cast<void>(math::decompose(current_world(world, entity), scale, rotation, translation));
    return math::to_v4(rotation);
}

auto Component::position() const -> math::v3
{
    assert(is_valid());
    const ecs::World &world{game_world()};
    const ecs::entity_id entity{entity_of(_id)};
    if (!world.has<Parent>(entity))
    {
        return world.get<Position>(entity)->value;
    }
    const math::m4x4 to_world{current_world_stored(world, entity)};
    return {.x = to_world._41, .y = to_world._42, .z = to_world._43};
}

auto Component::scale() const -> math::v3
{
    assert(is_valid());
    const ecs::World &world{game_world()};
    const ecs::entity_id entity{entity_of(_id)};
    if (!world.has<Parent>(entity))
    {
        return world.get<Scale>(entity)->value;
    }
    math::vec scale{};
    math::vec rotation{};
    math::vec translation{};
    static_cast<void>(math::decompose(current_world(world, entity), scale, rotation, translation));
    return math::to_v3(scale);
}

auto Component::local_rotation() const -> math::v4
{
    assert(is_valid());
    return game_world().get<Rotation>(entity_of(_id))->value;
}

auto Component::local_position() const -> math::v3
{
    assert(is_valid());
    return game_world().get<Position>(entity_of(_id))->value;
}

auto Component::local_scale() const -> math::v3
{
    assert(is_valid());
    return game_world().get<Scale>(entity_of(_id))->value;
}

auto Component::right() const -> math::v3
{
    assert(is_valid());
    return local_frame_of(game_world(), entity_of(_id)).right;
}

auto Component::up() const -> math::v3
{
    assert(is_valid());
    return local_frame_of(game_world(), entity_of(_id)).up;
}

auto Component::front() const -> math::v3
{
    assert(is_valid());
    return local_frame_of(game_world(), entity_of(_id)).front;
}

auto Component::local_frame() const -> math::m3x3
{
    assert(is_valid());
    const LocalFrame frame{local_frame_of(game_world(), entity_of(_id))};
    return {
        ._11 = frame.right.x,
        ._12 = frame.right.y,
        ._13 = frame.right.z,
        ._21 = frame.up.x,
        ._22 = frame.up.y,
        ._23 = frame.up.z,
        ._31 = frame.front.x,
        ._32 = frame.front.y,
        ._33 = frame.front.z};
}

auto Component::calculate_local_position(const math::v3 delta) const -> math::v3
{
    assert(is_valid());
    const math::mat frame{math::load(local_frame())};
    const math::vec local_position{math::transform3(math::load(delta), frame)};
    return math::to_v3(math::load(position()) + local_position);
}

auto Component::calculate_absolute_rotation(const math::v3 rotation) const -> math::v4
{
    assert(is_valid());
    return math::to_v4(math::quat_from_euler(math::load(rotation)));
}

auto Component::calculate_local_rotation(const math::v3 delta) const -> math::v4
{
    assert(is_valid());
    const math::vec d{math::quat_from_euler(math::load(delta))};
    const math::vec q{math::load(rotation())};
    return math::to_v4(math::quat_mul(d, q));
}

auto Component::calculate_world_rotation(const math::v3 delta) const -> math::v4
{
    assert(is_valid());
    math::v3 axis{.x = 1.f, .y = 0.f, .z = 0.f};
    f32 angle{delta.x};

    if (std::abs(delta.x) < math::epsilon)
    {
        if (std::abs(delta.z) < math::epsilon)
        {
            axis = {.x = 0.f, .y = 1.f, .z = 0.f};
            angle = delta.y;
        }
        else if (std::abs(delta.y) < math::epsilon)
        {
            axis = {.x = 0.f, .y = 0.f, .z = 1.f};
            angle = delta.z;
        }
    }

    const math::vec a{math::load(axis)};
    const math::vec d{math::quat_from_axis_angle(a, angle)};
    const math::vec q{math::load(rotation())};

    return math::to_v4(math::quat_mul(q, d));
}

}
