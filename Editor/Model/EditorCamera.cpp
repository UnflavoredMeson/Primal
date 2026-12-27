// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorCamera.h"

#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace primal::editor::model
{
namespace
{

constexpr f32 max_pitch{math::half_pi - 0.01f};
constexpr f32 min_distance{0.05f};
constexpr f32 max_distance{10'000.f};
constexpr f32 min_view_width{0.01f};
constexpr f32 max_view_width{100'000.f};
constexpr f32 frame_margin{1.1f};
// The view cube's turn ends about 2.5e-4 before the face it goes to.
constexpr f32 axis_tolerance{1e-3f};
constexpr math::v3 world_up{.x = 0.f, .y = 1.f, .z = 0.f};

struct AxisView
{
    ViewKind kind;
    math::v3 front;
    math::v3 up;
};

constexpr std::array axis_views{
    AxisView{.kind = ViewKind::top, .front = {.y = -1.f}, .up = {.z = -1.f}},
    AxisView{.kind = ViewKind::bottom, .front = {.y = 1.f}, .up = {.z = 1.f}},
    AxisView{.kind = ViewKind::front, .front = {.z = -1.f}, .up = world_up},
    AxisView{.kind = ViewKind::back, .front = {.z = 1.f}, .up = world_up},
    AxisView{.kind = ViewKind::left, .front = {.x = 1.f}, .up = world_up},
    AxisView{.kind = ViewKind::right, .front = {.x = -1.f}, .up = world_up},
};

auto add(const math::v3 a, const math::v3 b, const f32 scale) -> math::v3
{
    return {.x = a.x + b.x * scale, .y = a.y + b.y * scale, .z = a.z + b.z * scale};
}

auto is_near(const math::v3 a, const math::v3 b) -> bool
{
    return std::abs(a.x - b.x) <= axis_tolerance && std::abs(a.y - b.y) <= axis_tolerance &&
           std::abs(a.z - b.z) <= axis_tolerance;
}

auto turned(const math::v3 direction, const math::v4 orientation) -> math::v3
{
    return math::to_v3(math::rotate3(math::load(direction), math::load(orientation)));
}

// Turns +Z to `front` and +Y to `up`, which are unit vectors at a right angle.
auto orientation_of(const math::v3 front, const math::v3 up) -> math::v4
{
    using namespace math;
    mat axes{mat_identity()};
    set_row(axes, 0, cross3(load(up), load(front)));
    set_row(axes, 1, load(up));
    set_row(axes, 2, load(front));
    return to_v4(quat_normalize(quat_from_rotation_matrix(axes)));
}

auto pitch_of(const math::v3 front) -> f32
{
    return std::asin(std::clamp(front.y, -1.f, 1.f));
}

auto turned_about(const math::v4 orientation, const math::v3 axis, const f32 angle) -> math::v4
{
    using namespace math;
    return to_v4(quat_normalize(quat_mul(load(orientation), quat_from_axis_angle(load(axis), angle))));
}

}

auto is_orthographic(const ViewKind kind) -> bool
{
    return kind != ViewKind::perspective;
}

auto view_kind_name(const ViewKind kind) -> std::string_view
{
    switch (kind)
    {
        case ViewKind::perspective: return "Perspective";
        case ViewKind::top: return "Top";
        case ViewKind::bottom: return "Bottom";
        case ViewKind::front: return "Front";
        case ViewKind::back: return "Back";
        case ViewKind::left: return "Left";
        case ViewKind::right: return "Right";
        case ViewKind::user: return "User";
    }
    return "User";
}

auto default_orientation() noexcept -> math::v4
{
    return math::quat_from_euler(math::v3{.x = 0.35f, .y = 0.f, .z = 0.f});
}

auto EditorCamera::front() const -> math::v3
{
    return turned({.x = 0.f, .y = 0.f, .z = 1.f}, orientation);
}

auto EditorCamera::up() const -> math::v3
{
    return turned(world_up, orientation);
}

auto EditorCamera::right() const -> math::v3
{
    // Right-handed: front x up, which is -X of what the orientation turns.
    return turned({.x = -1.f, .y = 0.f, .z = 0.f}, orientation);
}

auto EditorCamera::position() const -> math::v3
{
    // An orthographic camera stands where the depth range has its middle at the focus.
    return add(focus, front(), is_orthographic(kind) ? far_z * -0.5f : -distance);
}

auto EditorCamera::set_kind(const ViewKind new_kind, const f32 aspect_ratio) -> void
{
    if (new_kind == kind)
    {
        return;
    }
    if (kind == ViewKind::perspective)
    {
        perspective_orientation = orientation;
        view_width = std::clamp(
            2.f * distance * std::tan(field_of_view * math::pi * 0.5f) * aspect_ratio, min_view_width, max_view_width);
    }
    kind = new_kind;
    if (kind == ViewKind::perspective)
    {
        orientation = perspective_orientation;
    }
    for (const AxisView &axis : axis_views)
    {
        if (axis.kind == kind)
        {
            orientation = orientation_of(axis.front, axis.up);
        }
    }
}

auto EditorCamera::set_view_rotation(const math::m4x4 &view_matrix) -> void
{
    // The matrix's columns are the camera's right, up and back.
    const math::v3 new_front{.x = -view_matrix._13, .y = -view_matrix._23, .z = -view_matrix._33};
    const math::v3 new_up{.x = view_matrix._12, .y = view_matrix._22, .z = view_matrix._32};
    orientation = orientation_of(new_front, new_up);
    if (!is_orthographic(kind))
    {
        return;
    }
    kind = ViewKind::user;
    for (const AxisView &axis : axis_views)
    {
        if (is_near(new_front, axis.front) && is_near(new_up, axis.up))
        {
            kind = axis.kind;
            orientation = orientation_of(axis.front, axis.up);
        }
    }
}

auto EditorCamera::orbit(const f32 delta_yaw, const f32 delta_pitch) -> void
{
    if (delta_yaw == 0.f && delta_pitch == 0.f)
    {
        return;
    }
    if (is_orthographic(kind))
    {
        kind = ViewKind::user;
    }
    // The pitch stops before straight up and down. A view that is already there, as Top is, can only leave.
    const f32 pitch{pitch_of(front())};
    const f32 limit{std::max(max_pitch, std::abs(pitch))};
    const f32 new_pitch{std::clamp(pitch + delta_pitch, -limit, limit)};
    orientation = turned_about(orientation, right(), new_pitch - pitch);
    orientation = turned_about(orientation, world_up, delta_yaw);
}

auto EditorCamera::look(const f32 delta_yaw, const f32 delta_pitch) -> void
{
    if (is_orthographic(kind))
    {
        return;
    }
    const math::v3 eye{position()};
    orbit(delta_yaw, delta_pitch);
    focus = add(eye, front(), distance);
}

auto EditorCamera::pan(const f32 right_by, const f32 up_by) -> void
{
    focus = add(add(focus, right(), right_by), up(), up_by);
}

auto EditorCamera::zoom(const f32 steps) -> void
{
    zoom_at(steps, {}, 1.f);
}

auto EditorCamera::zoom_at(const f32 steps, const math::v2 mouse, const f32 aspect_ratio) -> void
{
    const f32 factor{std::pow(0.9f, steps)};
    if (!is_orthographic(kind))
    {
        distance = std::clamp(distance * factor, min_distance, max_distance);
        return;
    }
    const f32 width{std::clamp(view_width * factor, min_view_width, max_view_width)};
    const f32 half_change{(view_width - width) * 0.5f};
    pan(mouse.x * half_change, mouse.y * half_change / aspect_ratio);
    view_width = width;
}

auto EditorCamera::fly(const math::v3 move, const f32 seconds) -> void
{
    if (is_orthographic(kind))
    {
        return;
    }
    const f32 step{fly_speed * seconds};
    pan(move.x * step, move.y * step);
    focus = add(focus, front(), move.z * step);
}

auto EditorCamera::set_fly_speed(const f32 speed) -> void
{
    fly_speed = std::clamp(speed, min_fly_speed, max_fly_speed);
}

auto EditorCamera::frame(const math::v3 center, const f32 radius, const f32 aspect_ratio) -> void
{
    focus = center;
    if (is_orthographic(kind))
    {
        view_width =
            std::clamp(2.f * frame_margin * radius * std::max(1.f, aspect_ratio), min_view_width, max_view_width);
        return;
    }
    // The narrower of the two directions.
    const f32 half_height{field_of_view * math::pi * 0.5f};
    const f32 half_angle{std::atan(std::tan(half_height) * std::min(1.f, aspect_ratio))};
    distance = std::clamp(std::max(1.f, frame_margin * radius / std::sin(half_angle)), min_distance, max_distance);
}

auto EditorCamera::view() const -> math::m4x4
{
    math::m4x4 result{};
    math::store(result, math::look_to_rh(math::load(position()), math::load(front()), math::load(up())));
    return result;
}

auto EditorCamera::projection(const f32 aspect_ratio) const -> math::m4x4
{
    math::m4x4 result{};
    // Near and far are swapped: the renderer uses reversed depth.
    math::store(
        result,
        is_orthographic(kind) ? math::orthographic_rh(view_width, view_width / aspect_ratio, far_z, near_z)
                              : math::perspective_fov_rh(field_of_view * math::pi, aspect_ratio, far_z, near_z));
    return result;
}

auto EditorCamera::gizmo_projection(const f32 aspect_ratio) const -> math::m4x4
{
    math::m4x4 result{};
    math::store(
        result,
        is_orthographic(kind) ? math::orthographic_rh(view_width, view_width / aspect_ratio, near_z, far_z)
                              : math::perspective_fov_rh(field_of_view * math::pi, aspect_ratio, near_z, far_z));
    return result;
}

auto EditorCamera::view_projection(const f32 aspect_ratio) const -> math::m4x4
{
    math::m4x4 result{};
    math::store(result, math::mul(math::load(view()), math::load(projection(aspect_ratio))));
    return result;
}

}
