// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Canvas.h"
#include "Model/EditorState.h"
#include "Utilities/MathTypes.h"

#include <vector>

namespace primal::editor::panels
{

// The scene from four sides, or from one that has the panel to itself (Alt+W). In each view:
//   middle drag or Alt + left drag: orbit    Shift + middle drag: pan    wheel: zoom
//   right drag: look, and fly with W A S D and Q E (Shift: faster; wheel: fly speed)
// In an orthographic one a middle drag pans, the wheel zooms at the mouse and nothing flies.
// The cube at the top right turns the view to the side that is clicked, and orbits when it is dragged.
// The gizmo changes what is selected. With Ctrl it goes in steps.
auto draw_viewport_panel(model::EditorState &state) -> void;

// The lines drawn over a view of `size` pixels: the grid, lights and cameras.
[[nodiscard]] auto viewport_lines(const model::EditorState &state, const model::EditorCamera &camera, math::v2 size)
    -> std::vector<ui::CanvasLine>;
// Moves the camera by a frame's input on its view of `size` pixels.
auto apply_camera_input(model::EditorCamera &camera, const ui::CanvasInput &input, math::v2 size, f32 seconds) -> void;

}
