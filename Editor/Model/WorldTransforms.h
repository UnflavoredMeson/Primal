// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Guid.h"
#include "Scene.h"
#include "Utilities/MathTypes.h"

#include <optional>

// Where the parts of a scene's data are in the world, computed as the engine's transforms do it.
namespace primal::editor::model
{

// The rotation of the transform's angles, and back (pitch, yaw and roll in degrees). Straight up or down, yaw and roll
// turn about the same axis: the roll is 0 then.
[[nodiscard]] auto rotation_of(const Transform &transform) -> math::v4;
[[nodiscard]] auto euler_degrees_of(const math::v4 &rotation) -> math::v3;

// The identity when the part isn't in the scene.
[[nodiscard]] auto world_matrix(const Scene &scene, const Guid &part) -> math::m4x4;
// The transform that puts something at `world` under a parent. Nothing when there is none, as under a scale of 0.
[[nodiscard]] auto local_transform(const math::m4x4 &world, const math::m4x4 &parent) -> std::optional<Transform>;

[[nodiscard]] auto is_finite(const Transform &transform) -> bool;

}
