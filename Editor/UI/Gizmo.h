// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

// The handles that move, turn or scale an object in a view (ImGuizmo).
namespace primal::editor::ui
{

enum class GizmoOperation : u8
{
    move,
    rotate,
    scale, // always along the object's own axes
};

enum class GizmoSpace : u8
{
    world,
    local,
};

struct GizmoView
{
    math::v2 origin; // the canvas's top-left corner on the screen, see content_origin()
    math::v2 size;
    math::m4x4 view;
    math::m4x4 projection; // near is 0 and far is 1
    bool is_orthographic{false};
    bool takes_mouse{true}; // false: the mouse is the canvas's, wherever the handles are
};

struct GizmoResult
{
    bool is_dragged{false}; // from the click until the button is up
};

// Right after the canvas with that id, whose clicks on a handle it takes. A click with Alt is the camera's. A drag
// changes `matrix`, the object's place in the world. Several canvases can show the gizmo of one object: a drag is only
// the one's that it began in.
[[nodiscard]] auto gizmo(
    const char *canvas_id,
    const GizmoView &view,
    GizmoOperation operation,
    GizmoSpace space,
    math::m4x4 &matrix) -> GizmoResult;

struct ViewCubeResult
{
    bool is_turned{false}; // `view` changed
    bool is_used{false};   // the mouse is on it or drags it
    math::v2 drag{};       // the mouse's way in this frame while it drags the cube
};

[[nodiscard]] auto view_cube_size() -> f32; // on this display

// A cube that shows which way the view with that matrix looks, over a canvas. A click on a face, an edge or a corner
// turns `view` to look at it, over some frames; a change of the view from elsewhere ends that. Dragging turns nothing
// by itself: the caller's camera orbits.
[[nodiscard]] auto view_cube(const char *id, math::m4x4 &view, math::v2 origin, f32 size) -> ViewCubeResult;

}
