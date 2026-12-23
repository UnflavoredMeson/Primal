// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Utilities/MathTypes.h"

#include <array>
#include <optional>

// World points to view pixels (from the top-left, y down), for lines drawn over a scene view.
namespace primal::editor::model
{

// Nothing for a point behind the camera.
[[nodiscard]] auto project_point(const math::m4x4 &view_projection, math::v3 world, math::v2 size)
    -> std::optional<math::v2>;

// The part of the line in front of the camera; nothing when all of it is behind.
[[nodiscard]] auto project_line(const math::m4x4 &view_projection, math::v3 a, math::v3 b, math::v2 size)
    -> std::optional<std::array<math::v2, 2>>;

}
