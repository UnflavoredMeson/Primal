// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

namespace primal::editor::model
{

// The scene view's camera: it orbits a focus point. Angles are radians, pitch up is positive; yaw 0 looks along +Z.
struct EditorCamera
{
    static constexpr f32 min_fly_speed{0.01f};
    static constexpr f32 max_fly_speed{10'000.f};

    math::v3 focus{.x = 0.f, .y = 0.f, .z = 0.f};
    f32 yaw{0.f};
    f32 pitch{-0.35f};
    f32 distance{10.f};
    f32 fly_speed{5.f};       // world units per second
    f32 field_of_view{0.25f}; // vertical, as a fraction of pi
    f32 near_z{0.1f};
    f32 far_z{1000.f};

    [[nodiscard]] auto front() const -> math::v3;
    [[nodiscard]] auto position() const -> math::v3;
    [[nodiscard]] auto rotation() const -> math::v4; // a quaternion that turns +Z to front()

    auto orbit(f32 delta_yaw, f32 delta_pitch) -> void; // around the focus
    auto look(f32 delta_yaw, f32 delta_pitch) -> void;  // in place: the focus moves
    auto pan(f32 right, f32 up) -> void;                // world units along the view's right and up
    auto zoom(f32 steps) -> void;                       // positive steps come closer
    auto fly(math::v3 move, f32 seconds) -> void;       // x right, y up, z forward, at fly_speed
    auto set_fly_speed(f32 speed) -> void;              // clamped
    auto frame(math::v3 center, f32 radius) -> void;    // a sphere fills the view

    [[nodiscard]] auto view() const -> math::m4x4;
    // With near at 0 and far at 1, for the gizmo.
    [[nodiscard]] auto gizmo_projection(f32 aspect_ratio) const -> math::m4x4;
    // As the renderer's cameras build it (reversed depth).
    [[nodiscard]] auto view_projection(f32 aspect_ratio) const -> math::m4x4;
};

}
