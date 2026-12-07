// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Transform.h"

#include "Utilities/MathSimd.h"

#include <utility>

import primal.frame;
import primal.jobs;

namespace primal::transform
{
namespace
{

// The three axes are kept as separate vectors; the matrix is built when it's needed.
struct LocalFrame
{
    math::v3 right{.x = 1.f, .y = 0.f, .z = 0.f};
    math::v3 up{.x = 0.f, .y = 1.f, .z = 0.f};
    math::v3 front{.x = 0.f, .y = 0.f, .z = 1.f};

    [[nodiscard]] constexpr auto matrix() const -> math::m3x3
    {
        return math::m3x3{
            ._11 = right.x,
            ._12 = right.y,
            ._13 = right.z,
            ._21 = up.x,
            ._22 = up.y,
            ._23 = up.z,
            ._31 = front.x,
            ._32 = front.y,
            ._33 = front.z};
    }
};

utl::vector<math::m4x4> to_world;
utl::vector<math::m4x4> inv_world;
utl::vector<math::v4> rotations;
utl::vector<LocalFrame> local_frames;
utl::vector<math::v3> positions;
utl::vector<math::v3> scales;
utl::vector<u8> has_transform;
utl::vector<u8> matrix_update_queued;
utl::vector<id::id_type> dirty_transform_indices;
utl::vector<u8> changes_from_previous_frame;
u8 read_write_flag;

auto calculate_transform_matrices(const id::id_type index) -> void
{
    assert(rotations.size() > index);
    assert(positions.size() > index);
    assert(scales.size() > index);

    const math::vec r{math::load(rotations[index])};
    const math::vec t{math::load(positions[index])};
    const math::vec s{math::load(scales[index])};

    math::mat world{math::affine_transform(s, math::vec_zero(), r, t)};
    math::store(to_world[index], world);

    // NOTE: (F. Luna) Intro to DirectX 12, section 8.2.2
    math::set_row(world, 3, math::vec_set(0.f, 0.f, 0.f, 1.f));
    const math::mat inverse_world{math::inverse(world)};
    math::store(inv_world[index], inverse_world);

    has_transform[index] = 1;
}

auto mark_transform_dirty(const id::id_type index) -> void
{
    has_transform[index] = 0;
    if (!matrix_update_queued[index])
    {
        matrix_update_queued[index] = 1;
        dirty_transform_indices.push_back(index);
    }
}

auto calculate_local_frame(const math::v4 &rotation, LocalFrame &result) -> void
{
    const LocalFrame frame{};

    const math::vec rotation_quat{math::load(rotation)};
    const math::vec right{math::normalize3(math::rotate3(math::load(frame.right), rotation_quat))};
    const math::vec up{math::normalize3(math::rotate3(math::load(frame.up), rotation_quat))};
    const math::vec front{math::normalize3(math::cross3(right, up))};

    math::store(result.right, right);
    math::store(result.up, up);
    math::store(result.front, front);
}

auto set_rotation(const TransformId id, const math::v4 &rotation_quaternion) -> void
{
    const u32 index{id::index(id)};
    rotations[index] = rotation_quaternion;
    calculate_local_frame(rotation_quaternion, local_frames[index]);
    mark_transform_dirty(index);
    changes_from_previous_frame[index] |= std::to_underlying(ComponentFlag::rotation);
}

auto set_position(const TransformId id, const math::v3 &position) -> void
{
    const u32 index{id::index(id)};
    positions[index] = position;
    mark_transform_dirty(index);
    changes_from_previous_frame[index] |= std::to_underlying(ComponentFlag::position);
}

auto set_scale(const TransformId id, const math::v3 &scale) -> void
{
    const u32 index{id::index(id)};
    scales[index] = scale;
    mark_transform_dirty(index);
    changes_from_previous_frame[index] |= std::to_underlying(ComponentFlag::scale);
}

}

auto create(const InitInfo info, const game_entity::Entity entity) -> Component
{
    assert(entity.is_valid());
    const id::id_type entity_index{id::index(entity.get_id())};
    const math::v4 rotation{.x = info.rotation[0], .y = info.rotation[1], .z = info.rotation[2], .w = info.rotation[3]};
    const math::v3 position{.x = info.position[0], .y = info.position[1], .z = info.position[2]};
    const math::v3 scale{.x = info.scale[0], .y = info.scale[1], .z = info.scale[2]};

    if (positions.size() > entity_index)
    {
        rotations[entity_index] = rotation;
        calculate_local_frame(rotation, local_frames[entity_index]);
        positions[entity_index] = position;
        scales[entity_index] = scale;
        changes_from_previous_frame[entity_index] = static_cast<u8>(std::to_underlying(ComponentFlag::all));
    }
    else
    {
        assert(positions.size() == entity_index);
        to_world.emplace_back();
        inv_world.emplace_back();
        rotations.emplace_back(rotation);
        local_frames.emplace_back();
        calculate_local_frame(rotations.back(), local_frames.back());
        positions.emplace_back(position);
        scales.emplace_back(scale);
        has_transform.emplace_back(static_cast<u8>(0));
        matrix_update_queued.emplace_back(static_cast<u8>(0));
        changes_from_previous_frame.emplace_back(static_cast<u8>(std::to_underlying(ComponentFlag::all)));
    }
    mark_transform_dirty(entity_index);

    // NOTE: each entity has a transform component. Therefor, id's for transform components
    //       are exactly the same as entity ids.
    return Component{TransformId{entity.get_id()}};
}

auto remove([[maybe_unused]] const Component c) -> void
{
    assert(c.is_valid());
}

auto get_transform_matrices(const game_entity::EntityId id, math::m4x4 &world, math::m4x4 &inverse_world) -> void
{
    assert(game_entity::Entity{id}.is_valid());

    const id::id_type entity_index{id::index(id)};
    assert(
        (frame::phase() != frame::Phase::render || has_transform[entity_index]) &&
        "Transform matrices must be updated before the render phase.");
    if (!has_transform[entity_index])
    {
        calculate_transform_matrices(entity_index);
    }

    world = to_world[entity_index];
    inverse_world = inv_world[entity_index];
}

auto update_matrices() -> void
{
    const u32 count{static_cast<u32>(dirty_transform_indices.size())};
    jobs::parallel_for(
        count,
        128,
        [](const u32 begin, const u32 end)
        {
            for (u32 i{begin}; i < end; ++i)
            {
                const id::id_type index{dirty_transform_indices[i]};
                if (!has_transform[index])
                {
                    calculate_transform_matrices(index);
                }
                matrix_update_queued[index] = 0;
            }
        });
    dirty_transform_indices.clear();
}

auto get_updated_components_flags(const game_entity::EntityId *const ids, const u32 count, u8 *const flags) -> void
{
    assert(ids && count && flags);
    read_write_flag = 1;

    for (u32 i{0}; i < count; ++i)
    {
        assert(game_entity::Entity{ids[i]}.is_valid());
        flags[i] = changes_from_previous_frame[id::index(ids[i])];
    }
}

auto update(const ComponentCache *const cache, const u32 count) -> void
{
    assert(cache && count);

    // NOTE: clearing "changes_from_previous_frame" happens once every frame when there will be no reads and the caches
    // are
    //       about to be applied by calling this function (i.e. the rest of the current frame will only have writes).
    if (read_write_flag)
    {
        memset(changes_from_previous_frame.data(), 0, changes_from_previous_frame.size());
        read_write_flag = 0;
    }

    for (u32 i{0}; i < count; ++i)
    {
        const ComponentCache &c{cache[i]};
        assert(Component{c.id}.is_valid());

        if (c.flags & std::to_underlying(ComponentFlag::rotation))
        {
            set_rotation(c.id, c.rotation);
        }

        if (c.flags & std::to_underlying(ComponentFlag::position))
        {
            set_position(c.id, c.position);
        }

        if (c.flags & std::to_underlying(ComponentFlag::scale))
        {
            set_scale(c.id, c.scale);
        }
    }
}

auto Component::rotation() const -> math::v4
{
    assert(is_valid());
    return rotations[id::index(_id)];
}

auto Component::position() const -> math::v3
{
    assert(is_valid());
    return positions[id::index(_id)];
}

auto Component::scale() const -> math::v3
{
    assert(is_valid());
    return scales[id::index(_id)];
}

auto Component::right() const -> math::v3
{
    assert(is_valid());
    return local_frames[id::index(_id)].right;
}

auto Component::up() const -> math::v3
{
    assert(is_valid());
    return local_frames[id::index(_id)].up;
}

auto Component::front() const -> math::v3
{
    assert(is_valid());
    return local_frames[id::index(_id)].front;
}

auto Component::local_frame() const -> math::m3x3
{
    assert(is_valid());
    return local_frames[id::index(_id)].matrix();
}

auto Component::calculate_local_position(const math::v3 delta) const -> math::v3
{
    assert(is_valid());
    const id::id_type index{id::index(_id)};
    const math::m3x3 local_frame_matrix{local_frames[index].matrix()};
    const math::mat frame{math::load(local_frame_matrix)};
    const math::vec local_position{math::transform3(math::load(delta), frame)};
    const math::vec world_position{math::load(positions[index])};
    return math::to_v3(math::add(world_position, local_position));
}

auto Component::calculate_absolute_rotation(const math::v3 rotation) const -> math::v4
{
    assert(is_valid());
    return math::to_v4(math::quat_from_euler(math::load(rotation)));
}

auto Component::calculate_local_rotation(const math::v3 delta) const -> math::v4
{
    assert(is_valid());
    const id::id_type index{id::index(_id)};

    const math::vec d{math::quat_from_euler(math::load(delta))};
    const math::vec q{math::load(rotations[index])};
    return math::to_v4(math::quat_mul(d, q));
}

auto Component::calculate_world_rotation(const math::v3 delta) const -> math::v4
{
    assert(is_valid());
    math::v3 axis{.x = 1.f, .y = 0.f, .z = 0.f};
    f32 angle{delta.x};

    if (abs(delta.x) < math::epsilon)
    {
        if (abs(delta.z) < math::epsilon)
        {
            axis = {.x = 0.f, .y = 1.f, .z = 0.f};
            angle = delta.y;
        }
        else if (abs(delta.y) < math::epsilon)
        {
            axis = {.x = 0.f, .y = 0.f, .z = 1.f};
            angle = delta.z;
        }
    }

    const id::id_type index{id::index(_id)};

    const math::vec a{math::load(axis)};
    const math::vec d{math::quat_from_axis_angle(a, angle)};
    const math::vec q{math::load(rotations[index])};

    return math::to_v4(math::quat_mul(q, d));
}

}
