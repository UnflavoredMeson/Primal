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

#include <algorithm>
#include <array>
#include <cmath>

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

// The gizmo's size on the screen, whatever the view's.
constexpr f32 handle_length{64.f};
constexpr f32 largest_share{0.35f}; // of the view's smaller side

// In ImGuizmo's unit: half of the view's larger side.
auto gizmo_size(const math::v2 view) -> f32
{
    const f32 length{
        std::min(handle_length * ImGui::GetStyle().FontScaleDpi, std::min(view.x, view.y) * largest_share)};
    return 2.f * length / std::max(view.x, view.y);
}

// An axis that points at an orthographic view's eye has no length there, but ImGuizmo still finds its handle around the
// gizmo's center. A drag of it would send the object far away. Not for turning: that axis has the best ring.
auto hide_axis_to_eye(
    const GizmoView &view,
    const GizmoOperation operation,
    const bool is_world,
    const math::m4x4 &matrix) -> void
{
    std::array<bool, 3> is_hidden{};
    if (view.is_orthographic && operation != GizmoOperation::rotate)
    {
        constexpr f32 parallel{0.9999f};
        const math::m4x4 &v{view.view};
        const std::array to_eye{v._13, v._23, v._33};
        const std::array<std::array<f32, 3>, 3> axes{
            {{matrix._11, matrix._12, matrix._13},
             {matrix._21, matrix._22, matrix._23},
             {matrix._31, matrix._32, matrix._33}}};
        for (size_t i{0}; i < 3; ++i)
        {
            const std::array<f32, 3> &axis{axes[i]};
            const f32 length{std::hypot(axis[0], axis[1], axis[2])};
            const f32 along{
                is_world ? to_eye[i]
                         : (axis[0] * to_eye[0] + axis[1] * to_eye[1] + axis[2] * to_eye[2]) / std::max(length, 1e-6f)};
            is_hidden[i] = std::abs(along) > parallel;
        }
    }
    ImGuizmo::SetAxisMask(is_hidden[0], is_hidden[1], is_hidden[2]);
}

// ImGuizmo looks at the window under the mouse, but here a window has several gizmos, and a drag goes on over other
// windows. The gizmo gets its own window while its canvas has the mouse or it is dragged, and another one otherwise.
class MouseWindow
{
  public:
    explicit MouseWindow(const bool has_mouse)
        : _window{ImGui::GetCurrentContext()->HoveredWindow}
    {
        ImGui::GetCurrentContext()->HoveredWindow =
            has_mouse ? ImGui::GetCurrentWindow() : ImGui::FindWindowByName("gizmo"); // ImGuizmo's own, always there
    }
    ~MouseWindow()
    {
        ImGui::GetCurrentContext()->HoveredWindow = _window;
    }
    MouseWindow(const MouseWindow &) = delete;
    auto operator=(const MouseWindow &) -> MouseWindow & = delete;
    MouseWindow(MouseWindow &&) = delete;
    auto operator=(MouseWindow &&) -> MouseWindow & = delete;

  private:
    ImGuiWindow *_window;
};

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
    const ImGuiID canvas{ImGui::GetID(canvas_id)};
    ImGuizmo::BeginFrame();
    ImGuizmo::PushID(canvas_id);
    const ImGuiContext &g{*ImGui::GetCurrentContext()};
    const MouseWindow mouse_window{g.HoveredId == canvas || g.ActiveId == canvas || ImGuizmo::IsUsing()};
    const HiddenCanvas hidden{canvas};
    set_colors();
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetOrthographic(view.is_orthographic);
    ImGuizmo::SetGizmoSizeClipSpace(gizmo_size(view.size));
    hide_axis_to_eye(view, operation, space == GizmoSpace::world && operation != GizmoOperation::scale, matrix);
    // An axis keeps its direction when the camera goes to its other side.
    ImGuizmo::AllowAxisFlip(false);
    ImGuizmo::SetRect(view.origin.x, view.origin.y, view.size.x, view.size.y);
    const ImGuizmo::OPERATION handles{to_imguizmo(operation)};
    // Every ray of an orthographic view goes along its direction: beside the eye nothing changes.
    const math::m4x4 seen_from{view.is_orthographic ? view.view : beside(view.view, matrix)};
    ImDrawList &draw_list{*ImGui::GetWindowDrawList()};
    const int clip_count{draw_list._ClipRectStack.Size};
    // The engine's matrices have rows where ImGuizmo's have columns, and vectors on the other side: the same memory.
    ImGuizmo::Manipulate(
        &seen_from._11,
        &view.projection._11,
        handles,
        space == GizmoSpace::world ? ImGuizmo::WORLD : ImGuizmo::LOCAL,
        &matrix._11);
    // It leaves its own behind when the object is behind the camera.
    while (draw_list._ClipRectStack.Size > clip_count)
    {
        draw_list.PopClipRect();
    }
    const bool is_dragged{ImGuizmo::IsUsing()};
    ImGuizmo::PopID();
    return {.is_dragged = is_dragged};
}

}
