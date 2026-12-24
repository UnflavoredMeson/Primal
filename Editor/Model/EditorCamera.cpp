// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorCamera.h"

#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <algorithm>
#include <cmath>

namespace primal::editor::model
{
namespace
{

constexpr f32 max_pitch{math::half_pi - 0.01f};
constexpr f32 min_distance{0.05f};
constexpr f32 max_distance{10'000.f};
constexpr math::v3 world_up{.x = 0.f, .y = 1.f, .z = 0.f};

auto add(const math::v3 a, const math::v3 b, const f32 scale) -> math::v3
{
    return {.x = a.x + b.x * scale, .y = a.y + b.y * scale, .z = a.z + b.z * scale};
}

// The view's right and up (right-handed: right = front x up).
auto axes(const math::v3 front, math::v3 &right, math::v3 &up) -> void
{
    using namespace math;
    const vec f{load(front)};
    const vec r{normalize3(cross3(f, load(world_up)))};
    right = to_v3(r);
    up = to_v3(cross3(r, f));
}

}

auto EditorCamera::front() const -> math::v3
{
    return {.x = std::sin(yaw) * std::cos(pitch), .y = std::sin(pitch), .z = std::cos(yaw) * std::cos(pitch)};
}

auto EditorCamera::position() const -> math::v3
{
    return add(focus, front(), -distance);
}

auto EditorCamera::rotation() const -> math::v4
{
    return math::quat_from_euler(math::v3{.x = -pitch, .y = yaw, .z = 0.f});
}

auto EditorCamera::orbit(const f32 delta_yaw, const f32 delta_pitch) -> void
{
    yaw += delta_yaw;
    pitch = std::clamp(pitch + delta_pitch, -max_pitch, max_pitch);
}

auto EditorCamera::look(const f32 delta_yaw, const f32 delta_pitch) -> void
{
    const math::v3 eye{position()};
    orbit(delta_yaw, delta_pitch);
    focus = add(eye, front(), distance);
}

auto EditorCamera::pan(const f32 right, const f32 up) -> void
{
    math::v3 r{};
    math::v3 u{};
    axes(front(), r, u);
    focus = add(add(focus, r, right), u, up);
}

auto EditorCamera::zoom(const f32 steps) -> void
{
    distance = std::clamp(distance * std::pow(0.9f, steps), min_distance, max_distance);
}

auto EditorCamera::fly(const math::v3 move, const f32 seconds) -> void
{
    const math::v3 f{front()};
    math::v3 r{};
    math::v3 u{};
    axes(f, r, u);
    const f32 step{fly_speed * seconds};
    focus = add(add(add(focus, r, move.x * step), u, move.y * step), f, move.z * step);
}

auto EditorCamera::set_fly_speed(const f32 speed) -> void
{
    fly_speed = std::clamp(speed, min_fly_speed, max_fly_speed);
}

auto EditorCamera::frame(const math::v3 center, const f32 radius) -> void
{
    focus = center;
    distance = std::clamp(
        std::max(1.f, 1.1f * radius / std::sin(field_of_view * math::pi * 0.5f)), min_distance, max_distance);
}

auto EditorCamera::view() const -> math::m4x4
{
    math::m4x4 result{};
    math::store(result, math::look_to_rh(math::load(position()), math::load(front()), math::load(world_up)));
    return result;
}

auto EditorCamera::gizmo_projection(const f32 aspect_ratio) const -> math::m4x4
{
    math::m4x4 result{};
    math::store(result, math::perspective_fov_rh(field_of_view * math::pi, aspect_ratio, near_z, far_z));
    return result;
}

auto EditorCamera::view_projection(const f32 aspect_ratio) const -> math::m4x4
{
    using namespace math;
    // Near and far are swapped: the renderer uses reversed depth.
    const mat projection{perspective_fov_rh(field_of_view * pi, aspect_ratio, far_z, near_z)};
    m4x4 result{};
    store(result, mul(load(view()), projection));
    return result;
}

}
