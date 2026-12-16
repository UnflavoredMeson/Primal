// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common.h"
#include "CommonHeaders.h"
#include "Components/Entity.h"
#include "Components/Transform.h"
#include "EngineAPI/RenderComponents.h"
#include "Id.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"
#include "Utilities/Threading.h"
#include "Utilities/Vector.h"

#include <algorithm>
#include <utility>

using namespace primal;

auto to_quat(const math::v3 angles, const bool is_degrees) -> math::v4
{
    const math::v3 radians{is_degrees ? math::to_radians(angles) : angles};
    return math::quat_from_euler(radians);
}

namespace
{

struct TransformComponent
{
    f32 position[3];
    f32 rotation[3];
    f32 scale[3];

    auto to_init_info() const -> transform::InitInfo
    {
        transform::InitInfo info{};
        memcpy(&info.position[0], &position[0], sizeof(position));
        memcpy(&info.scale[0], &scale[0], sizeof(scale));
        const math::v3 rot{.x = rotation[0], .y = rotation[1], .z = rotation[2]};
        const math::v4 rot_quat{to_quat(rot, true)};
        memcpy(&info.rotation[0], &rot_quat.x, sizeof(info.rotation));
        return info;
    }
};

struct MeshComponent
{
    id::id_type geometry_content_id;
    u32 material_count;
    id::id_type *material_ids;

    auto to_mesh_renderer() const -> render::MeshRenderer
    {
        render::MeshRenderer mesh{};
        mesh.geometry = geometry_content_id;
        mesh.material_count = std::min(material_count, render::max_mesh_materials);
        if (material_ids)
        {
            for (u32 i{0}; i < mesh.material_count; ++i)
            {
                mesh.materials[i] = material_ids[i];
            }
        }
        return mesh;
    }
};

struct GameEntityDescriptor
{
    TransformComponent transform;
    MeshComponent mesh;
};

auto get_euler_angles_from_local_frame(const math::m3x3 &m) -> math::v3
{
    float pitch{0.f}, yaw{0.f}, roll{0.f};
    // Assuming front is Z, up is Y and right is X
    if (m._32 < 1.f)
    {
        if (m._32 > -1.f)
        {
            pitch = asinf(-m._32);
            yaw = atan2f(m._31, m._33);
            roll = atan2f(m._12, m._22);
        }
        else
        {
            // m._32 == -1
            pitch = math::half_pi;
            yaw = -atan2f(-m._13, m._11);
            roll = 0.f;
        }
    }
    else
    {
        // m._32 == +1
        pitch = -math::half_pi;
        yaw = atan2f(-m._13, m._11);
        roll = 0.f;
    }

    return {.x = pitch * math::to_deg, .y = yaw * math::to_deg, .z = roll * math::to_deg};
}

auto get_local_pos(const math::v3 pos, const u32 id) -> math::v3
{
    const transform::Component xform{transform::TransformId{id}};
    return xform.calculate_local_position(pos);
}

auto get_world_quat(const math::v3 w, const u32 id) -> math::v4
{
    const math::v3 radians{math::to_radians(w)};
    const transform::Component xform{transform::TransformId{id}};
    return xform.calculate_world_rotation(radians);
}

auto get_local_quat(const math::v3 w, const u32 id) -> math::v4
{
    const math::v3 radians{math::to_radians(w)};
    const transform::Component xform{transform::TransformId{id}};
    return xform.calculate_local_rotation(radians);
}

auto get_absolute_quat(const math::v3 w, const u32 id) -> math::v4
{
    const math::v3 radians{math::to_radians(w)};
    const transform::Component xform{transform::TransformId{id}};
    return xform.calculate_absolute_rotation(radians);
}
}

utl::ticket_mutex mutex{};

EDITOR_INTERFACE auto CreateGameEntity(GameEntityDescriptor *const e) -> id::id_type
{
    const std::scoped_lock lock{mutex};
    assert(e);
    const GameEntityDescriptor &desc{*e};
    transform::InitInfo transform_info{desc.transform.to_init_info()};
    const game_entity::Entity entity{game_entity::create(game_entity::EntityInfo{.transform = &transform_info})};
    if (entity.is_valid() && id::is_valid(desc.mesh.geometry_content_id))
    {
        game_entity::world().add(entity.get_id(), desc.mesh.to_mesh_renderer());
    }
    return entity.get_id();
}

EDITOR_INTERFACE auto RemoveGameEntity(const id::id_type id) -> void
{
    const std::scoped_lock lock{mutex};
    assert(id::is_valid(id));
    game_entity::remove(game_entity::EntityId{id});
}

EDITOR_INTERFACE auto UpdateComponent(
    const id::id_type entity_id,
    GameEntityDescriptor *const e,
    const ComponentType::Type type) -> b32
{
    const std::scoped_lock lock{mutex};
    assert(id::is_valid(entity_id) && e && type != ComponentType::Type::transform);
    if (type != ComponentType::Type::geometry)
    {
        return 0;
    }
    const GameEntityDescriptor &desc{*e};
    if (id::is_valid(desc.mesh.geometry_content_id))
    {
        game_entity::world().add(entity_id, desc.mesh.to_mesh_renderer());
        return 1;
    }
    game_entity::world().remove<render::MeshRenderer>(entity_id);
    return 0;
}

EDITOR_INTERFACE auto GetComponentId(const id::id_type entity_id, const ComponentType::Type type) -> id::id_type
{
    const std::scoped_lock lock{mutex};
    assert(id::is_valid(entity_id));
    const game_entity::Entity entity{game_entity::EntityId{entity_id}};

    switch (type)
    {
        case ComponentType::Type::transform: return entity.transform().get_id();
        case ComponentType::Type::geometry:
        {
            const render::MeshRenderer *const mesh{game_entity::world().get<render::MeshRenderer>(entity_id)};
            return mesh ? mesh->geometry : id::invalid_id;
        }
        default: return id::invalid_id;
    }
}

EDITOR_INTERFACE auto GetPosition(
    const id::id_type *const ids,
    f32 *const x,
    f32 *const y,
    f32 *const z,
    const u32 count) -> void
{
    assert(ids && count);
    const std::scoped_lock lock{mutex};

    for (u32 i{0}; i < count; ++i)
    {
        assert(
            transform::TransformId{ids[i]} == game_entity::Entity{game_entity::EntityId{ids[i]}}.transform().get_id());
        // NOTE: transform id is the same as entity id
        const transform::TransformId id{ids[i]};
        const transform::Component t{id};
        const math::v3 pos{t.position()};
        x[i] = pos.x;
        y[i] = pos.y;
        z[i] = pos.z;
    }
}

EDITOR_INTERFACE auto GetRotation(
    const id::id_type *const ids,
    f32 *const x,
    f32 *const y,
    f32 *const z,
    const u32 count) -> void
{
    assert(ids && count);
    const std::scoped_lock lock{mutex};

    for (u32 i{0}; i < count; ++i)
    {
        assert(
            transform::TransformId{ids[i]} == game_entity::Entity{game_entity::EntityId{ids[i]}}.transform().get_id());
        // NOTE: transform id is the same as entity id
        const transform::TransformId id{ids[i]};
        const transform::Component t{id};
        const math::v3 euler{get_euler_angles_from_local_frame(t.local_frame())};
        x[i] = euler.x;
        y[i] = euler.y;
        z[i] = euler.z;
    }
}

EDITOR_INTERFACE auto GetScale(const id::id_type *const ids, f32 *const x, f32 *const y, f32 *const z, const u32 count)
    -> void
{
    assert(ids && count);
    const std::scoped_lock lock{mutex};

    for (u32 i{0}; i < count; ++i)
    {
        assert(
            transform::TransformId{ids[i]} == game_entity::Entity{game_entity::EntityId{ids[i]}}.transform().get_id());
        // NOTE: transform id is the same as entity id
        const transform::TransformId id{ids[i]};
        const transform::Component t{id};
        const math::v3 scale{t.scale()};
        x[i] = scale.x;
        y[i] = scale.y;
        z[i] = scale.z;
    }
}

EDITOR_INTERFACE auto SetPosition(
    const id::id_type *const ids,
    const f32 *const x,
    const f32 *const y,
    const f32 *const z,
    const u32 count,
    const b32 is_local) -> void
{
    assert(ids && count);
    const std::scoped_lock lock{mutex};

    for (u32 i{0}; i < count; ++i)
    {
        const math::v3 v{.x = x[i], .y = y[i], .z = z[i]};
        const game_entity::Entity entity{game_entity::EntityId{ids[i]}};
        assert(transform::TransformId{ids[i]} == entity.transform().get_id());
        // NOTE: transform id is the same as entity id
        entity.set_position(is_local ? get_local_pos(v, ids[i]) : v);
    }
}

EDITOR_INTERFACE auto SetRotation(
    const id::id_type *const ids,
    const f32 *const x,
    const f32 *const y,
    const f32 *const z,
    const u32 count,
    const u32 frame) -> void
{
    assert(ids && count);
    const std::scoped_lock lock{mutex};

    using frame_fn_ptr = math::v4 (*)(math::v3, u32);
    frame_fn_ptr frame_fn{&get_absolute_quat};

    const auto rotation_frame{static_cast<transform::Space>(frame)};
    if (rotation_frame == transform::Space::local)
    {
        frame_fn = &get_local_quat;
    }
    else if (rotation_frame == transform::Space::world)
    {
        frame_fn = &get_world_quat;
    }

    for (u32 i{0}; i < count; ++i)
    {
        const math::v3 v{.x = x[i], .y = y[i], .z = z[i]};
        const game_entity::Entity entity{game_entity::EntityId{ids[i]}};
        assert(transform::TransformId{ids[i]} == entity.transform().get_id());
        // NOTE: transform id is the same as entity id
        entity.set_rotation(frame_fn(v, ids[i]));
    }
}

EDITOR_INTERFACE auto SetScale(
    const id::id_type *const ids,
    const f32 *const x,
    const f32 *const y,
    const f32 *const z,
    const u32 count,
    [[maybe_unused]] const b32 is_local) -> void
{
    assert(ids && count);
    const std::scoped_lock lock{mutex};

    for (u32 i{0}; i < count; ++i)
    {
        const game_entity::Entity entity{game_entity::EntityId{ids[i]}};
        assert(transform::TransformId{ids[i]} == entity.transform().get_id());
        // NOTE: transform id is the same as entity id
        entity.set_scale({.x = x[i], .y = y[i], .z = z[i]});
    }
}
