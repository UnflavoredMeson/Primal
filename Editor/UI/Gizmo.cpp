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
#include <unordered_map>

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

// ImGuizmo sets the highest bit of each channel of a face's color, which changes the hue. These have it already:
// halfway between the axis's color and white.
auto set_cube_colors() -> void
{
    ImVec4 *const colors{ImGuizmo::GetStyle().Colors};
    constexpr Color axes[3]{Color::axis_x, Color::axis_y, Color::axis_z};
    for (int i{0}; i < 3; ++i)
    {
        const u32 halved{color(axes[i]) >> 1u & 0x7f7f7fu};
        colors[ImGuizmo::DIRECTION_X + i] = ImGui::ColorConvertU32ToFloat4(halved | 0xff808080u);
    }
    colors[ImGuizmo::SELECTION] = ImGui::ColorConvertU32ToFloat4(color(Color::accent));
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

// The view cube reads the mouse itself and takes a click only while no item is held, but its own item is. A mouse that
// moves a little is still a click.
class CubeMouse
{
  public:
    explicit CubeMouse(const bool is_held)
        : _active{ImGui::GetCurrentContext()->ActiveId}
        , _delta{ImGui::GetIO().MouseDelta}
    {
        ImGuiIO &io{ImGui::GetIO()};
        const bool is_drag{is_held && ImGui::IsMouseDragging(ImGuiMouseButton_Left)};
        ImGui::GetCurrentContext()->ActiveId = 0;
        io.MouseDelta = is_drag ? ImVec2{1.f, 0.f} : ImVec2{};
    }
    ~CubeMouse()
    {
        ImGuiIO &io{ImGui::GetIO()};
        ImGui::GetCurrentContext()->ActiveId = _active;
        io.MouseDelta = _delta;
    }
    CubeMouse(const CubeMouse &) = delete;
    auto operator=(const CubeMouse &) -> CubeMouse & = delete;
    CubeMouse(CubeMouse &&) = delete;
    auto operator=(CubeMouse &&) -> CubeMouse & = delete;

  private:
    ImGuiID _active;
    ImVec2 _delta;
};

// ImGuizmo turns a view for some frames after a click and can't be stopped. A cube with another id knows nothing of it.
struct CubeTurn
{
    int generation{0}; // a part of the id
    bool is_running{false};
    math::m4x4 view{}; // as the last step left it
};
std::unordered_map<ImGuiID, CubeTurn> cube_turns;

auto is_same_rotation(const math::m4x4 &a, const math::m4x4 &b) -> bool
{
    constexpr f32 tolerance{0.001f}; // less than the mouse turns by one pixel
    const std::array differences{
        a._11 - b._11,
        a._12 - b._12,
        a._13 - b._13,
        a._21 - b._21,
        a._22 - b._22,
        a._23 - b._23,
        a._31 - b._31,
        a._32 - b._32,
        a._33 - b._33};
    return std::ranges::all_of(differences, [](const f32 difference) { return std::abs(difference) < tolerance; });
}

constexpr math::m4x4 identity{._11 = 1.f, ._22 = 1.f, ._33 = 1.f, ._44 = 1.f};
// ImGuizmo reads from the projection whether a view is right-handed, and takes an orthographic one for left-handed. The
// cube then answers with the opposite side. So it always gets this one.
constexpr math::m4x4 right_handed_projection{._11 = 1.f, ._22 = 1.f, ._33 = -1.f, ._34 = -1.f, ._43 = -0.1f};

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
    const MouseWindow mouse_window{
        view.takes_mouse && (g.HoveredId == canvas || g.ActiveId == canvas || ImGuizmo::IsUsing())};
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

auto view_cube_size() -> f32
{
    return 96.f * ImGui::GetStyle().FontScaleDpi;
}

auto view_cube(const char *const id, math::m4x4 &view, const math::v2 origin, const f32 size) -> ViewCubeResult
{
    ImGui::SetCursorScreenPos({origin.x, origin.y});
    ImGui::InvisibleButton(id, {size, size});
    const bool is_held{ImGui::IsItemActive()};
    const bool is_hovered{ImGui::IsItemHovered()};
    const math::m4x4 before{view};

    CubeTurn &turn{cube_turns[ImGui::GetItemID()]};
    if (turn.is_running && !is_same_rotation(view, turn.view))
    {
        ++turn.generation;
    }
    ImGuizmo::BeginFrame(); // so that IsUsingViewManipulate() is about this cube
    ImGuizmo::PushID(static_cast<int>(ImGui::GetItemID()));
    ImGuizmo::PushID(turn.generation);
    {
        const MouseWindow mouse_window{is_held || is_hovered};
        const CubeMouse mouse{is_held};
        set_cube_colors();
        ImGuizmo::SetDrawlist();
        math::m4x4 object{identity};
        ImGuizmo::ViewManipulate(
            &view._11,
            &right_handed_projection._11,
            ImGuizmo::TRANSLATE,
            ImGuizmo::WORLD,
            &object._11,
            1.f, // the distance to the focus, which only the rotation's user knows
            {origin.x, origin.y},
            {size, size},
            0);
    }
    ImGuizmo::PopID();
    ImGuizmo::PopID();
    if (is_held)
    {
        // ImGuizmo's own drag can't start from a view that looks straight up or down.
        view = before;
        turn.is_running = false;
        const bool is_drag{ImGui::IsMouseDragging(ImGuiMouseButton_Left)};
        const ImVec2 delta{ImGui::GetIO().MouseDelta};
        return {.is_used = true, .drag = is_drag ? math::v2{.x = delta.x, .y = delta.y} : math::v2{}};
    }
    // The last step is made in the frame in which it is no longer in use.
    const bool is_turned{turn.is_running};
    turn = {.generation = turn.generation, .is_running = ImGuizmo::IsUsingViewManipulate(), .view = view};
    return {.is_turned = is_turned, .is_used = is_hovered};
}

}
