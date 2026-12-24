// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Gizmo.h"

#include "Theme.h"

// ImGuizmo.h needs imgui.h before it.
// clang-format off
#include <imgui.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>
// clang-format on

namespace primal::editor::ui
{
namespace
{

auto set_colors() -> void
{
    ImVec4 *const colors{ImGuizmo::GetStyle().Colors};
    const auto to_vec4{[](const Color c) { return ImGui::ColorConvertU32ToFloat4(color(c)); }};
    constexpr Color axes[3]{Color::axis_x, Color::axis_y, Color::axis_z};
    for (int i{0}; i < 3; ++i)
    {
        colors[ImGuizmo::DIRECTION_X + i] = to_vec4(axes[i]);
        colors[ImGuizmo::PLANE_X + i] = to_vec4(axes[i]);
        colors[ImGuizmo::PLANE_X + i].w = 0.5f;
    }
    colors[ImGuizmo::SELECTION] = to_vec4(Color::accent);
}

auto to_imguizmo(const GizmoOperation operation) -> ImGuizmo::OPERATION
{
    switch (operation)
    {
        case GizmoOperation::move: return ImGuizmo::TRANSLATE;
        case GizmoOperation::rotate: return ImGuizmo::ROTATE;
        case GizmoOperation::scale: return ImGuizmo::SCALE;
    }
    return ImGuizmo::TRANSLATE;
}

// ImGuizmo finds the scale handle under the mouse where the mouse's ray meets the plane across it. An eye in that
// plane, as straight in front of an object, meets it in the eye itself and finds nothing. So it gets an eye that is
// about a pixel to the side.
auto beside(math::m4x4 view, const math::m4x4 &matrix) -> math::m4x4
{
    const f32 depth{matrix._41 * view._13 + matrix._42 * view._23 + matrix._43 * view._33 + view._43};
    view._41 += depth * 0.001f;
    view._42 += depth * 0.0007f;
    return view;
}

// ImGuizmo takes no click while any item is under the mouse or held, and the canvas is always one of them. This hides
// it from ImGuizmo, unless the camera uses it.
class HiddenCanvas
{
  public:
    explicit HiddenCanvas(const ImGuiID canvas)
        : _hovered{ImGui::GetCurrentContext()->HoveredId}
        , _hovered_before{ImGui::GetCurrentContext()->HoveredIdPreviousFrame}
        , _active{ImGui::GetCurrentContext()->ActiveId}
    {
        ImGuiContext &g{*ImGui::GetCurrentContext()};
        const bool is_camera_drag{_active == canvas && g.ActiveIdMouseButton != ImGuiMouseButton_Left};
        if (_hovered != canvas || g.IO.KeyAlt || is_camera_drag || (_active != 0 && _active != canvas))
        {
            return;
        }
        g.HoveredId = 0;
        g.HoveredIdPreviousFrame = 0;
        g.ActiveId = 0;
    }
    ~HiddenCanvas()
    {
        ImGuiContext &g{*ImGui::GetCurrentContext()};
        g.HoveredId = _hovered;
        g.HoveredIdPreviousFrame = _hovered_before;
        g.ActiveId = _active;
    }
    HiddenCanvas(const HiddenCanvas &) = delete;
    auto operator=(const HiddenCanvas &) -> HiddenCanvas & = delete;
    HiddenCanvas(HiddenCanvas &&) = delete;
    auto operator=(HiddenCanvas &&) -> HiddenCanvas & = delete;

  private:
    ImGuiID _hovered;
    ImGuiID _hovered_before;
    ImGuiID _active;
};

}

auto gizmo(
    const char *const canvas_id,
    const GizmoView &view,
    const GizmoOperation operation,
    const GizmoSpace space,
    math::m4x4 &matrix) -> GizmoResult
{
    const HiddenCanvas hidden{ImGui::GetID(canvas_id)};
    ImGuizmo::BeginFrame();
    set_colors();
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetOrthographic(false);
    // An axis keeps its direction when the camera goes to its other side.
    ImGuizmo::AllowAxisFlip(false);
    ImGuizmo::SetRect(view.origin.x, view.origin.y, view.size.x, view.size.y);
    const ImGuizmo::OPERATION handles{to_imguizmo(operation)};
    const math::m4x4 seen_from{beside(view.view, matrix)};
    // The engine's matrices have rows where ImGuizmo's have columns, and vectors on the other side: the same memory.
    ImGuizmo::Manipulate(
        &seen_from._11,
        &view.projection._11,
        handles,
        space == GizmoSpace::world ? ImGuizmo::WORLD : ImGuizmo::LOCAL,
        &matrix._11);
    return {.is_dragged = ImGuizmo::IsUsing()};
}

}
