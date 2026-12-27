// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

#include <string_view>

namespace primal::editor::model
{

// All but perspective are orthographic: along an axis, or turned freely (user).
enum class ViewKind : u8
{
    perspective,
    top,
    bottom,
    front, // looks along -Z: at the face of an actor that isn't turned
    back,
    left,
    right,
    user,
};

inline constexpr u32 view_kind_count{8};

[[nodiscard]] auto is_orthographic(ViewKind kind) -> bool;
[[nodiscard]] auto view_kind_name(ViewKind kind) -> std::string_view;
// Along +Z and a little down.
[[nodiscard]] auto default_orientation() noexcept -> math::v4;

// A view's camera: it orbits a focus point. Angles are radians; a positive pitch is up. A perspective one stands
// `distance` from the focus, an orthographic one shows `view_width` world units across.
struct EditorCamera
{
    static constexpr f32 min_fly_speed{0.01f};
    static constexpr f32 max_fly_speed{10'000.f};

    ViewKind kind{ViewKind::perspective};
    math::v3 focus{.x = 0.f, .y = 0.f, .z = 0.f};
    // Turns +Z to front() and +Y to up(). Yaw and pitch couldn't say which way is up when it looks straight down.
    math::v4 orientation{default_orientation()};
    f32 distance{10.f};
    f32 view_width{20.f};
    // What going back to perspective restores.
    math::v4 perspective_orientation{default_orientation()};
    f32 fly_speed{5.f};       // world units per second
    f32 field_of_view{0.25f}; // vertical, as a fraction of pi
    f32 near_z{0.1f};
    f32 far_z{1000.f};

    [[nodiscard]] auto front() const -> math::v3;
    [[nodiscard]] auto up() const -> math::v3;
    [[nodiscard]] auto right() const -> math::v3; // on the screen
    [[nodiscard]] auto position() const -> math::v3;

    // From perspective, an orthographic view shows as much as that did at the focus.
    auto set_kind(ViewKind new_kind, f32 aspect_ratio) -> void;
    // Turns as a view matrix does and keeps the focus. An orthographic camera gets the axis kind that looks this way,
    // or User.
    auto set_view_rotation(const math::m4x4 &view_matrix) -> void;

    auto orbit(f32 delta_yaw, f32 delta_pitch) -> void; // around the focus; an axis view becomes User
    auto look(f32 delta_yaw, f32 delta_pitch) -> void;  // in place: the focus moves. Perspective only
    auto pan(f32 right_by, f32 up_by) -> void;          // world units along the view's right and up
    auto zoom(f32 steps) -> void;                       // positive steps come closer
    // The same, but an orthographic view keeps the point under the mouse there. `mouse`: -1 to 1, y up.
    auto zoom_at(f32 steps, math::v2 mouse, f32 aspect_ratio) -> void;
    auto fly(math::v3 move, f32 seconds) -> void; // x right, y up, z forward, at fly_speed. Perspective only
    auto set_fly_speed(f32 speed) -> void;        // clamped
    auto frame(math::v3 center, f32 radius, f32 aspect_ratio) -> void; // a sphere fills the view

    [[nodiscard]] auto view() const -> math::m4x4;
    // As the renderer's cameras build it (reversed depth).
    [[nodiscard]] auto projection(f32 aspect_ratio) const -> math::m4x4;
    // With near at 0 and far at 1, for the gizmo.
    [[nodiscard]] auto gizmo_projection(f32 aspect_ratio) const -> math::m4x4;
    [[nodiscard]] auto view_projection(f32 aspect_ratio) const -> math::m4x4;
};

}
