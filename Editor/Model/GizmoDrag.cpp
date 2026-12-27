// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "GizmoDrag.h"

#include "EditorState.h"
#include "Edits.h"
#include "Selection.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>
#include <vector>

namespace primal::editor::model
{
namespace
{

using axis_values = std::array<f32, 3>;

constexpr f32 no_change{1e-4f}; // a smaller one is the matrix's rounding

auto to_axes(const math::v3 &v) -> axis_values
{
    return {v.x, v.y, v.z};
}

auto to_v3(const axis_values &v) -> math::v3
{
    return {.x = v[0], .y = v[1], .z = v[2]};
}

// A matrix's row: 0 to 2 are the axes, 3 is the position.
auto row(const math::m4x4 &matrix, const u32 index) -> axis_values
{
    const auto values{std::bit_cast<std::array<std::array<f32, 4>, 4>>(matrix)[index]};
    return {values[0], values[1], values[2]};
}

auto dot(const axis_values &a, const axis_values &b) -> f32
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

auto length(const axis_values &v) -> f32
{
    return std::sqrt(dot(v, v));
}

auto rounded(const f32 value, const f32 step) -> f32
{
    return std::round(value / step) * step;
}

auto find_part(const Scene &scene, const Guid &guid) -> const Part *
{
    const Actor *const owner{owner_of(scene, guid)};
    return owner != nullptr ? &*std::ranges::find(owner->parts, guid, &Part::guid) : nullptr;
}

// What the part hangs on, in the world. The identity when it hangs on nothing.
auto parent_of(const Scene &scene, const Guid &guid) -> Guid
{
    const Actor *const owner{owner_of(scene, guid)};
    const Part *const part{find_part(scene, guid)};
    if (owner == nullptr || part == nullptr)
    {
        return {};
    }
    return part->parent.is_valid() ? part->parent : owner->attached_to;
}

auto world_rotation(const Scene &scene, const Guid &guid) -> math::v4
{
    math::v4 rotation{.x = 0.f, .y = 0.f, .z = 0.f, .w = 1.f};
    Guid at{guid};
    while (const Part *const part{find_part(scene, at)})
    {
        rotation = math::quat_multiply(rotation, rotation_of(part->transform));
        at = parent_of(scene, at);
    }
    return rotation;
}

auto inverse_of(const math::v4 &rotation) -> math::v4
{
    return math::to_v4(math::quat_inverse(math::load(rotation)));
}

auto rotation_in(const math::m4x4 &matrix) -> std::optional<math::v4>
{
    math::vec scale{};
    math::vec rotation{};
    math::vec translation{};
    if (!math::decompose(math::load(matrix), scale, rotation, translation))
    {
        return std::nullopt;
    }
    return math::to_v4(rotation);
}

auto position_in(const math::m4x4 &matrix) -> math::v3
{
    return {.x = matrix._41, .y = matrix._42, .z = matrix._43};
}

// The position in the part's parent that is `world` in the world.
auto local_position(const Scene &scene, const Guid &part, const math::v3 &world) -> math::v3
{
    const math::m4x4 parent{world_matrix(scene, parent_of(scene, part))};
    math::m4x4 matrix{};
    math::store(matrix, math::mat_identity());
    matrix._41 = world.x;
    matrix._42 = world.y;
    matrix._43 = world.z;
    math::m4x4 local{};
    math::store(local, math::mul(math::load(matrix), math::inverse(math::load(parent))));
    return position_in(local);
}

// How far the drag moves everything in the world. Nothing when it doesn't.
auto movement(const GizmoDrag &drag, const GizmoSpace space, const bool is_snapping) -> std::optional<math::v3>
{
    const axis_values start{row(drag.start_matrix, 3)};
    const axis_values now{row(drag.matrix, 3)};
    const axis_values delta{now[0] - start[0], now[1] - start[1], now[2] - start[2]};
    axis_values movement{};
    bool is_changed{false};
    for (u32 i{0}; i < 3; ++i)
    {
        axis_values axis{};
        axis[i] = 1.f;
        if (space == GizmoSpace::local)
        {
            axis = row(drag.start_matrix, i);
        }
        f32 distance{dot(delta, axis)};
        if (std::abs(distance) < no_change)
        {
            continue;
        }
        if (is_snapping)
        {
            // In the world to its grid, along the own axes by whole steps.
            const f32 from{space == GizmoSpace::world ? start[i] : 0.f};
            distance = rounded(from + distance, move_step) - from;
        }
        is_changed = is_changed || distance != 0.f;
        for (u32 j{0}; j < 3; ++j)
        {
            movement[j] += axis[j] * distance;
        }
    }
    return is_changed ? std::optional{to_v3(movement)} : std::nullopt;
}

auto moved(const Scene &scene, const GizmoTarget &target, const math::v3 &movement) -> Transform
{
    Transform transform{target.start};
    const math::v3 start{position_in(target.start_matrix)};
    transform.position = local_position(
        scene, target.part, {.x = start.x + movement.x, .y = start.y + movement.y, .z = start.z + movement.z});
    return transform;
}

// The drag's turn from its start, about an axis of the world. Nothing when there is none.
auto turn_of(const GizmoDrag &drag, const bool is_snapping) -> std::optional<math::v4>
{
    const auto start{rotation_in(drag.start_matrix)};
    const auto now{rotation_in(drag.matrix)};
    if (!start || !now)
    {
        return std::nullopt;
    }
    math::v4 turn{math::quat_multiply(inverse_of(*start), *now)};
    if (turn.w < 0.f)
    {
        turn = {.x = -turn.x, .y = -turn.y, .z = -turn.z, .w = -turn.w};
    }
    const f32 sine{length({turn.x, turn.y, turn.z})};
    f32 angle{2.f * std::atan2(sine, turn.w)};
    if (is_snapping)
    {
        angle = rounded(angle, rotate_step_degrees * math::to_rad);
    }
    if (angle < no_change || sine < no_change / 2.f)
    {
        return std::nullopt;
    }
    const f32 scale{std::sin(angle / 2.f) / sine};
    return math::v4{.x = turn.x * scale, .y = turn.y * scale, .z = turn.z * scale, .w = std::cos(angle / 2.f)};
}

// Around the part that has the gizmo. `previous` are the angles that the part has now.
auto turned(
    const Scene &scene,
    const GizmoDrag &drag,
    const GizmoTarget &target,
    const math::v4 &turn,
    const math::v3 &previous) -> Transform
{
    Transform transform{target.start};
    const auto start{rotation_in(target.start_matrix)};
    if (!start)
    {
        return transform;
    }
    const math::v4 world{math::quat_multiply(*start, turn)};
    const math::v4 parent{world_rotation(scene, parent_of(scene, target.part))};
    transform.rotation_degrees =
        closest_degrees(euler_degrees_of(math::quat_multiply(world, inverse_of(parent))), previous);
    if (target.part != drag.part)
    {
        const math::v3 pivot{position_in(drag.start_matrix)};
        const math::v3 place{position_in(target.start_matrix)};
        const math::v3 arm{rotate({.x = place.x - pivot.x, .y = place.y - pivot.y, .z = place.z - pivot.z}, turn)};
        transform.position =
            local_position(scene, target.part, {.x = pivot.x + arm.x, .y = pivot.y + arm.y, .z = pivot.z + arm.z});
    }
    return transform;
}

auto scaled(const GizmoDrag &drag, const GizmoTarget &target, const bool is_snapping) -> Transform
{
    axis_values scale{to_axes(target.start.scale)};
    for (u32 i{0}; i < 3; ++i)
    {
        const f32 factor{length(row(drag.matrix, i))};
        if (std::abs(factor - 1.f) < no_change)
        {
            continue;
        }
        const f32 start{scale[i]};
        scale[i] *= factor;
        if (is_snapping)
        {
            // Not down to 0: nothing could bring it back.
            const f32 snapped{rounded(scale[i], scale_step)};
            scale[i] = snapped != 0.f ? snapped : std::copysign(scale_step, start);
        }
    }
    Transform transform{target.start};
    transform.scale = to_v3(scale);
    return transform;
}

// What the drag changes: the part with the gizmo, or the roots of several actors.
auto targets_of(const Scene &scene, const Selection &selection, const Guid &part) -> std::vector<GizmoTarget>
{
    std::vector<Guid> parts;
    for (const Guid &actor : topmost_actors(scene, selected_actors(selection)))
    {
        if (const Actor *const found{find_actor(scene, actor)})
        {
            parts.push_back(found->parts.front().guid);
        }
    }
    if (parts.empty())
    {
        parts.push_back(part);
    }
    std::vector<GizmoTarget> targets;
    targets.reserve(parts.size());
    for (const Guid &guid : parts)
    {
        targets.push_back(
            {.part = guid, .start = find_part(scene, guid)->transform, .start_matrix = gizmo_matrix(scene, guid)});
    }
    return targets;
}

}

auto closest_degrees(const math::v3 degrees, const math::v3 previous) -> math::v3
{
    const axis_values from{to_axes(previous)};
    const auto closest{[&](axis_values angles)
                       {
                           f32 distance{0.f};
                           for (u32 i{0}; i < 3; ++i)
                           {
                               angles[i] += 360.f * std::round((from[i] - angles[i]) / 360.f);
                               distance += std::abs(from[i] - angles[i]);
                           }
                           return std::pair{distance, angles};
                       }};
    // Every rotation has two sets of angles.
    const auto first{closest(to_axes(degrees))};
    const auto second{closest({180.f - degrees.x, degrees.y + 180.f, degrees.z + 180.f})};
    return to_v3(second.first < first.first ? second.second : first.second);
}

auto gizmo_target(const EditorState &state) -> std::optional<Guid>
{
    const Scene *const scene{active_scene(state)};
    if (scene == nullptr)
    {
        return std::nullopt;
    }
    const Actor *const actor{find_actor(*scene, state.selection.actor)};
    switch (state.selection.kind)
    {
        case SelectionKind::part:
        {
            // Of an instance only the root is its own.
            const bool is_there{
                actor != nullptr && std::ranges::contains(actor->parts, state.selection.part, &Part::guid)};
            const bool can_move{
                is_there && (!actor->prefab.is_valid() || actor->parts.front().guid == state.selection.part)};
            return can_move ? std::optional{state.selection.part} : std::nullopt;
        }
        case SelectionKind::actor:
        case SelectionKind::behavior: return actor != nullptr ? std::optional{actor->parts.front().guid} : std::nullopt;
        case SelectionKind::none:
        case SelectionKind::scene: break;
    }
    return std::nullopt;
}

auto gizmo_matrix(const Scene &scene, const Guid &part) -> math::m4x4
{
    const math::m4x4 world{world_matrix(scene, part)};
    math::m4x4 result{};
    math::store(
        result,
        math::affine_transform(
            math::load(math::v3{.x = 1.f, .y = 1.f, .z = 1.f}),
            math::quat_identity(),
            math::load(world_rotation(scene, part)),
            math::load(math::v3{.x = world._41, .y = world._42, .z = world._43})));
    return result;
}

auto begin_gizmo_drag(EditorState &state, const u32 view) -> void
{
    end_gizmo_drag(state);
    const Scene *const scene{active_scene(state)};
    const std::optional<Guid> target{gizmo_target(state)};
    if (scene == nullptr || !target)
    {
        return;
    }
    end_merge(state);
    const math::m4x4 matrix{gizmo_matrix(*scene, *target)};
    state.gizmo.drag = GizmoDrag{
        .view = view,
        .part = *target,
        .start_matrix = matrix,
        .matrix = matrix,
        .targets = targets_of(*scene, state.selection, *target),
    };
}

auto update_gizmo_drag(EditorState &state, const math::m4x4 &matrix, const bool is_snapping) -> void
{
    std::optional<GizmoDrag> &drag{state.gizmo.drag};
    const Scene *const scene{active_scene(state)};
    if (!drag)
    {
        return;
    }
    if (scene == nullptr || find_part(*scene, drag->part) == nullptr)
    {
        end_gizmo_drag(state);
        return;
    }
    drag->matrix = matrix;
    const GizmoOperation operation{state.gizmo.operation};
    const auto way{operation == GizmoOperation::move ? movement(*drag, state.gizmo.space, is_snapping) : std::nullopt};
    const auto turn{operation == GizmoOperation::rotate ? turn_of(*drag, is_snapping) : std::nullopt};
    std::vector<PartTransform> transforms;
    for (const GizmoTarget &target : drag->targets)
    {
        const Part *const part{find_part(*scene, target.part)};
        if (part == nullptr)
        {
            end_gizmo_drag(state);
            return;
        }
        const Transform &now{part->transform};
        Transform transform{target.start};
        if (way)
        {
            transform = moved(*scene, target, *way);
        }
        else if (turn)
        {
            transform = turned(*scene, *drag, target, *turn, now.rotation_degrees);
        }
        else if (operation == GizmoOperation::scale)
        {
            transform = scaled(*drag, target, is_snapping);
        }
        // Under a parent with a scale of 0 no position is the right one: the part stays where it is.
        transforms.push_back({.part = target.part, .transform = is_finite(transform) ? transform : now});
    }
    report(state, set_transforms(state, transforms));
}

auto end_gizmo_drag(EditorState &state) -> void
{
    if (state.gizmo.drag)
    {
        state.gizmo.drag.reset();
        end_merge(state);
    }
}

}
