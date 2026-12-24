// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Canvas.h"
#include "Model/EditorState.h"
#include "Utilities/MathTypes.h"

#include <vector>

namespace primal::editor::panels
{

// The scene through the editor camera, with a ground grid.
//   middle drag or Alt + left drag: orbit    Shift + middle drag: pan    wheel: zoom
//   right drag: look, and fly with W A S D and Q E (Shift: faster; wheel: fly speed)
// The gizmo changes what is selected. With Ctrl it goes in steps.
auto draw_viewport_panel(model::EditorState &state) -> void;

// The lines drawn over a view of `size` pixels.
[[nodiscard]] auto viewport_lines(const model::EditorState &state, math::v2 size) -> std::vector<ui::CanvasLine>;
// Moves the camera by a frame's input on the viewport.
auto apply_camera_input(model::EditorCamera &camera, const ui::CanvasInput &input, f32 seconds) -> void;

}
