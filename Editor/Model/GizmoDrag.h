// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "Scene.h"
#include "Utilities/MathTypes.h"

#include <optional>
#include <vector>

// Moving, turning and scaling what is selected with the viewport's gizmo. The gizmo changes a matrix; a drag turns that
// into a new transform of the part and is one undo step.
namespace primal::editor::model
{

struct EditorState;

enum class GizmoOperation : u8
{
    move,
    rotate,
    scale, // always along the part's own axes
};

enum class GizmoSpace : u8
{
    world,
    local, // the part's own axes
};

inline constexpr f32 move_step{0.5f}; // while snapping
inline constexpr f32 rotate_step_degrees{15.f};
inline constexpr f32 scale_step{0.1f};

// A part that a drag changes, as it was at the start.
struct GizmoTarget
{
    Guid part;
    Transform start;
    math::m4x4 start_matrix; // as gizmo_matrix() gives it
};

struct GizmoDrag
{
    u32 view{0}; // the one whose gizmo is dragged
    Guid part;   // the one with the gizmo. Not a target when it hangs on one.
    math::m4x4 start_matrix;
    math::m4x4 matrix; // the gizmo's own, before snapping
    std::vector<GizmoTarget> targets;
};

struct GizmoState
{
    GizmoOperation operation{GizmoOperation::move};
    GizmoSpace space{GizmoSpace::world};
    std::optional<GizmoDrag> drag;
};

// The part that has the gizmo: the selected one, or the root of the selected actor or of the selected behavior's. Of
// several actors the main one's. None for the other parts of a prefab's instance.
[[nodiscard]] auto gizmo_target(const EditorState &state) -> std::optional<Guid>;
// Where the part is and how it is turned in the world, without its scale.
[[nodiscard]] auto gizmo_matrix(const Scene &scene, const Guid &part) -> math::m4x4;

// Several actors move and turn as one object around the main one, and each is scaled in its place. Nothing happens
// without a part that has the gizmo.
auto begin_gizmo_drag(EditorState &state, u32 view = 0) -> void;
// `matrix` is what the gizmo made of the one it was given.
auto update_gizmo_drag(EditorState &state, const math::m4x4 &matrix, bool is_snapping) -> void;
auto end_gizmo_drag(EditorState &state) -> void;

// The same rotation as `degrees`, with the angles that are closest to `previous`: a turn past 90 degrees doesn't jump.
[[nodiscard]] auto closest_degrees(math::v3 degrees, math::v3 previous) -> math::v3;

}
