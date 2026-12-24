// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Scene.h"
#include "Selection.h"
#include "Utilities/MathTypes.h"

#include <vector>

// Lines in the world for what the renderer doesn't show: lights and cameras.
namespace primal::editor::model
{

struct MarkerLine
{
    math::v3 a;
    math::v3 b;
    bool is_selected{false};
};

// A small symbol for each light and camera, about the same size on the screen at every distance from `eye`. What is
// selected also shows its reach: a light's range and cone, and what a camera sees.
[[nodiscard]] auto scene_markers(const Scene &scene, const Selection &selection, math::v3 eye)
    -> std::vector<MarkerLine>;

}
