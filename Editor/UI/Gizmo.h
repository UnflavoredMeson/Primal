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

}
