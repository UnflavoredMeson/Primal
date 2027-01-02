// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Viewport.h"

#include "Gizmo.h"
#include "Layout.h"
#include "Model/GizmoDrag.h"
#include "Model/PrefabEditing.h"
#include "Model/ProjectActions.h"
#include "Model/SceneMarkers.h"
#include "Model/ViewLayout.h"
#include "Model/ViewMath.h"
#include "Model/ViewportPicking.h"
#include "Model/ViewportState.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace primal::editor::panels
{
namespace
{

constexpr s32 grid_extent{50}; // meters to each side of the origin
constexpr s32 grid_major_step{10};
constexpr f32 grid_thickness{1.f};

// Radians per pixel, and the share of the distance per pixel.
constexpr f32 orbit_speed{0.005f};
constexpr f32 look_speed{0.004f};
constexpr f32 pan_speed{0.0015f};
constexpr f32 fast_fly{3.f};
constexpr f32 fly_speed_step{1.2f}; // per wheel notch

constexpr math::v2 overlay_margin{.x = 8.f, .y = 8.f};

constexpr std::array<const char *, model::view_count> canvas_ids{"##view0", "##view1", "##view2", "##view3"};
constexpr std::array<const char *, model::view_count> overlay_ids{"view 0", "view 1", "view 2", "view 3"};

// Where a view is on the screen.
struct Area
{
    math::v2 origin;
    math::v2 size;
};

auto to_ui(const model::GizmoOperation operation) -> ui::GizmoOperation
{
    switch (operation)
    {
        case model::GizmoOperation::move: return ui::GizmoOperation::move;
        case model::GizmoOperation::rotate: return ui::GizmoOperation::rotate;
        case model::GizmoOperation::scale: return ui::GizmoOperation::scale;
    }
    return ui::GizmoOperation::move;
}

// True while the mouse drags a handle, and in the frame that ends it: a click on a handle is a short drag.
[[nodiscard]] auto draw_gizmo(
    model::EditorState &state,
    const u32 index,
    const Area &area,
    const bool is_snapping,
    const bool takes_mouse) -> bool
{
    const model::Scene *const scene{model::active_scene(state)};
    const std::optional<model::Guid> target{model::gizmo_target(state)};
    if (scene == nullptr || !target)
    {
        model::end_gizmo_drag(state);
        return false;
    }
    model::GizmoState &gizmo{state.gizmo};
    const bool is_drag_here{gizmo.drag && gizmo.drag->view == index};
    // A turn adds up in the matrix, so it gets its own one back. The others start from where the part is.
    math::m4x4 matrix{
        is_drag_here && gizmo.operation == model::GizmoOperation::rotate ? gizmo.drag->matrix
                                                                         : model::gizmo_matrix(*scene, *target)};
    const model::EditorCamera &camera{state.viewport.views.at(index).camera};
    const ui::GizmoView view{
        .origin = area.origin,
        .size = area.size,
        .view = camera.view(),
        .projection = camera.gizmo_projection(area.size.x / area.size.y),
        .is_orthographic = model::is_orthographic(camera.kind),
        .takes_mouse = takes_mouse};
    const ui::GizmoResult result{ui::gizmo(
        canvas_ids.at(index),
        view,
        to_ui(gizmo.operation),
        gizmo.space == model::GizmoSpace::world ? ui::GizmoSpace::world : ui::GizmoSpace::local,
        matrix)};
    if (!result.is_dragged)
    {
        if (is_drag_here)
        {
            model::end_gizmo_drag(state);
        }
        return is_drag_here;
    }
    if (!is_drag_here)
    {
        model::begin_gizmo_drag(state, index);
    }
    model::update_gizmo_drag(state, matrix, is_snapping);
    return true;
}

// `has_gizmo`: it was a click on a handle.
auto apply_click(model::EditorState &state, const u32 index, const ui::CanvasInput &input, const bool has_gizmo) -> void
{
    if (!input.is_clicked)
    {
        return;
    }
    state.viewport.views.at(index).was_picked_in = !has_gizmo;
    if (!has_gizmo)
    {
        model::click_view(
            state,
            {.view = index,
             .position = input.click,
             .is_toggle = input.ctrl,
             .is_part = input.is_second_press && !input.ctrl});
    }
}

// The bar of the prefab that is edited.
auto draw_prefab_buttons(model::EditorState &state, const std::string_view name) -> void
{
    ui::text(ui::Color::accent, std::format("{} {}", ICON_LC_PACKAGE_OPEN, name));
    ui::same_line();
    if (ui::button(ICON_LC_SAVE " Save Prefab", model::is_prefab_modified(state)))
    {
        state.after_panels.emplace_back([](model::EditorState &s) { model::save_opened_prefab(s); });
    }
    ui::same_line();
    if (ui::button(ICON_LC_X " Close"))
    {
        state.after_panels.emplace_back([](model::EditorState &s)
                                        { model::request(s, {.type = model::ProjectAction::Type::close_prefab}); });
    }
}

// User isn't one to choose: orbiting an orthographic view makes it.
auto draw_kind_menu(model::ViewportState &viewport, const u32 index) -> void
{
    const model::ViewKind current{viewport.views.at(index).camera.kind};
    if (!ui::begin_menu_button(std::format("{}###kind", model::view_kind_name(current)).c_str()))
    {
        return;
    }
    for (u32 i{0}; i < model::view_kind_count; ++i)
    {
        const model::ViewKind kind{static_cast<model::ViewKind>(i)};
        bool is_current{kind == current};
        if (kind != model::ViewKind::user &&
            ui::menu_item(std::string{model::view_kind_name(kind)}.c_str(), is_current))
        {
            model::set_view_kind(viewport, index, kind);
        }
    }
    ui::end_context_menu();
}

// True when the view shall have the panel to itself, or give it back.
[[nodiscard]] auto draw_toolbar(model::EditorState &state, const u32 index) -> bool
{
    model::GizmoState &gizmo{state.gizmo};
    draw_kind_menu(state.viewport, index);
    ui::same_line();
    const bool is_maximized{state.viewport.layout.maximized.has_value()};
    const bool is_toggled{ui::icon_button(
        is_maximized ? ICON_LC_MINIMIZE_2 "###maximize" : ICON_LC_MAXIMIZE_2 "###maximize",
        is_maximized ? "Show all views (Alt+W)" : "Maximize (Alt+W)")};
    ui::same_line();
    const auto operation_button{
        [&](const char *const label, const model::GizmoOperation operation, const char *const tooltip)
        {
            bool is_on{gizmo.operation == operation};
            if (ui::toggle_button(label, is_on, tooltip))
            {
                gizmo.operation = operation;
            }
            ui::same_line();
        }};
    operation_button(ICON_LC_MOVE "##move", model::GizmoOperation::move, "Move (W)");
    operation_button(ICON_LC_ROTATE_3D "##rotate", model::GizmoOperation::rotate, "Rotate (E)");
    operation_button(ICON_LC_SCALE_3D "##scale", model::GizmoOperation::scale, "Scale (R)");
    bool is_world{gizmo.space == model::GizmoSpace::world};
    if (ui::toggle_button(ICON_LC_GLOBE "##world", is_world, "Along the world's axes, or the object's own"))
    {
        gizmo.space = is_world ? model::GizmoSpace::world : model::GizmoSpace::local;
    }
    return is_toggled;
}

// The two directions of the grid: along the screen's right and up, where the view looks along an axis.
struct GridPlane
{
    math::v3 u;
    math::v3 v;
    ui::Color u_color;
    ui::Color v_color;
};

auto grid_plane(const model::ViewKind kind) -> GridPlane
{
    constexpr math::v3 x{.x = 1.f, .y = 0.f, .z = 0.f};
    constexpr math::v3 y{.x = 0.f, .y = 1.f, .z = 0.f};
    constexpr math::v3 z{.x = 0.f, .y = 0.f, .z = 1.f};
    using enum model::ViewKind;
    switch (kind)
    {
        case front:
        case back: return {.u = x, .v = y, .u_color = ui::Color::axis_x, .v_color = ui::Color::axis_y};
        case left:
        case right: return {.u = z, .v = y, .u_color = ui::Color::axis_z, .v_color = ui::Color::axis_y};
        case perspective:
        case top:
        case bottom:
        case user: break;
    }
    return {.u = x, .v = z, .u_color = ui::Color::axis_x, .v_color = ui::Color::axis_z}; // the ground
}

auto apply_orthographic_input(model::EditorCamera &camera, const ui::CanvasInput &input, const math::v2 size) -> void
{
    const math::v2 delta{input.mouse_delta};
    if (input.middle)
    {
        const f32 unit{camera.view_width / size.x}; // what is under the mouse stays there
        camera.pan(-delta.x * unit, delta.y * unit);
    }
    else if (input.left && input.alt && (delta.x != 0.f || delta.y != 0.f))
    {
        camera.orbit(-delta.x * orbit_speed, -delta.y * orbit_speed);
    }
    if (input.wheel != 0.f && !input.right)
    {
        camera.zoom_at(input.wheel, input.mouse, size.x / size.y);
    }
}

// Before the views: a splitter can be grabbed a little inside of them.
auto draw_splitters(model::ViewLayout &layout, const Area &panel) -> void
{
    const math::v2 first{model::view_rects(layout, panel.size)[0].value_or(model::ViewRect{}).size};
    const math::v2 line{.x = panel.origin.x + first.x, .y = panel.origin.y + first.y};
    constexpr f32 width{model::splitter_pixels};
    const auto move{
        [&](const ui::SplitterResult &result, const bool moves_x, const bool moves_y)
        {
            if (result.is_dragged || result.is_reset)
            {
                // Half a pixel more: the views' sizes are rounded down.
                const auto share{[&](const f32 position, const f32 extent)
                                 {
                                     return result.is_reset
                                                ? 0.5f
                                                : model::clamp_split((position + 0.5f) / (extent - width), extent);
                                 }};
                layout.split_x = moves_x ? share(result.position.x - panel.origin.x, panel.size.x) : layout.split_x;
                layout.split_y = moves_y ? share(result.position.y - panel.origin.y, panel.size.y) : layout.split_y;
            }
        }};
    using enum ui::SplitterAxis;
    const ui::SplitterResult crossing{ui::splitter("##split_xy", line, {.x = width, .y = width}, both)};
    const ui::SplitterResult columns_line{
        ui::splitter("##split_x", {.x = line.x, .y = panel.origin.y}, {.x = width, .y = panel.size.y}, columns)};
    const ui::SplitterResult rows_line{
        ui::splitter("##split_y", {.x = panel.origin.x, .y = line.y}, {.x = panel.size.x, .y = width}, rows)};
    move(crossing, true, true);
    move(columns_line, true, false);
    move(rows_line, false, true);
}

// At the view's top right, with the frame rate below it. A view that has no room for them beside the toolbar and what
// is below it, `toolbar_width` wide, shows none.
auto draw_view_cube(model::EditorState &state, const u32 index, const Area &area, const f32 toolbar_width) -> void
{
    const f32 size{ui::view_cube_size()};
    const std::string frame_rate{state.frame_stats.text()};
    const math::v2 plate{ui::text_plate_size(frame_rate)};
    const f32 width{std::max(size, plate.x)};
    if (area.size.x < toolbar_width + width + 3.f * overlay_margin.x ||
        area.size.y < size + plate.y + 3.f * overlay_margin.y)
    {
        return;
    }
    model::ViewportState &viewport{state.viewport};
    model::EditorCamera &camera{viewport.views.at(index).camera};
    const f32 right{area.origin.x + area.size.x - overlay_margin.x};
    const f32 top{area.origin.y + overlay_margin.y};
    ui::begin_overlay(overlay_ids.at(index), area.origin, area.size, {});
    math::m4x4 view_matrix{camera.view()};
    const ui::ViewCubeResult cube{ui::view_cube("##cube", view_matrix, {.x = right - size, .y = top}, size)};
    if (cube.is_turned)
    {
        model::turn_view(viewport, index, view_matrix);
    }
    if (cube.drag.x != 0.f || cube.drag.y != 0.f)
    {
        camera.orbit(-cube.drag.x * orbit_speed, -cube.drag.y * orbit_speed);
    }
    if (cube.is_used)
    {
        viewport.last_active = index;
    }
    if (!frame_rate.empty())
    {
        ui::text_plate({.x = right - plate.x, .y = top + size + overlay_margin.y}, frame_rate);
    }
    ui::end_overlay();
}

// True when it shall be maximized, or give the panel back.
[[nodiscard]] auto draw_view(model::EditorState &state, const u32 index, const Area &area, const bool has_prefab_bar)
    -> bool
{
    model::ViewportState &viewport{state.viewport};
    model::ViewState &view{viewport.views.at(index)};
    view.is_visible = true;
    view.wanted_size = {.x = static_cast<u32>(area.size.x), .y = static_cast<u32>(area.size.y)};
    ui::set_content_origin(area.origin);
    const ui::CanvasInput input{
        ui::canvas(canvas_ids.at(index), view.surface, area.size, viewport_lines(state, view.camera, area.size))};
    // Where the camera was when the picture and the lines were made.
    // The first click of a double click may have brought the gizmo under the mouse: the second isn't for it.
    const bool is_double_click{input.is_second_press && view.was_picked_in};
    apply_click(state, index, input, draw_gizmo(state, index, area, input.ctrl, !is_double_click));
    if (input.is_hovered || input.is_dragging)
    {
        viewport.last_active = index;
        if (!viewport.layout.maximized)
        {
            ui::outline(area.origin, area.size, ui::color(ui::Color::accent));
        }
    }
    ui::begin_overlay(overlay_ids.at(index), area.origin, area.size, overlay_margin);
    const bool is_toggled{draw_toolbar(state, index)};
    const model::Prefab *const prefab{has_prefab_bar ? model::opened_prefab(state) : nullptr};
    if (prefab != nullptr)
    {
        draw_prefab_buttons(state, prefab->name);
    }
    const math::v2 toolbar{ui::end_overlay()};
    draw_view_cube(state, index, area, toolbar.x);

    apply_camera_input(view.camera, input, area.size, ui::frame_time());
    if (input.right && input.wheel != 0.f)
    {
        model::set_fly_speed(viewport, view.camera.fly_speed);
    }
    return is_toggled;
}

}

auto viewport_lines(const model::EditorState &state, const model::EditorCamera &camera, const math::v2 size)
    -> std::vector<ui::CanvasLine>
{
    std::vector<ui::CanvasLine> lines;
    if (size.x <= 0.f || size.y <= 0.f)
    {
        return lines;
    }
    const math::m4x4 view_projection{camera.view_projection(size.x / size.y)};
    const auto add{
        [&](const math::v3 a, const math::v3 b, const ui::Color color)
        {
            if (const auto line{model::project_line(view_projection, a, b, size)})
            {
                lines.push_back(
                    {.a = (*line)[0], .b = (*line)[1], .color = ui::color(color), .thickness = grid_thickness});
            }
        }};
    // Through the origin: every tenth line brighter, the axes in their colors.
    const GridPlane plane{grid_plane(camera.kind)};
    const auto point{
        [&](const f32 along_u, const f32 along_v) -> math::v3
        {
            return {
                .x = plane.u.x * along_u + plane.v.x * along_v,
                .y = plane.u.y * along_u + plane.v.y * along_v,
                .z = plane.u.z * along_u + plane.v.z * along_v};
        }};
    constexpr f32 extent{static_cast<f32>(grid_extent)};
    for (s32 i{-grid_extent}; i <= grid_extent; ++i)
    {
        const f32 at{static_cast<f32>(i)};
        const ui::Color color{i % grid_major_step == 0 ? ui::Color::grid_major : ui::Color::grid};
        add(point(at, -extent), point(at, extent), i == 0 ? plane.v_color : color);
        add(point(-extent, at), point(extent, at), i == 0 ? plane.u_color : color);
    }
    if (const model::Scene *const scene{model::active_scene(state)})
    {
        for (const auto &[part, a, b, is_selected] :
             model::scene_markers(*scene, state.selection, camera, state.meshes))
        {
            add(a, b, is_selected ? ui::Color::accent : ui::Color::text);
        }
    }
    return lines;
}

auto apply_camera_input(
    model::EditorCamera &camera,
    const ui::CanvasInput &input,
    const math::v2 size,
    const f32 seconds) -> void
{
    if (model::is_orthographic(camera.kind))
    {
        apply_orthographic_input(camera, input, size);
        return;
    }
    const math::v2 delta{input.mouse_delta};
    if (input.right)
    {
        camera.look(-delta.x * look_speed, -delta.y * look_speed);
        camera.set_fly_speed(camera.fly_speed * std::pow(fly_speed_step, input.wheel));
        camera.fly(input.move, seconds * (input.shift ? fast_fly : 1.f));
        return;
    }
    if (input.middle && input.shift)
    {
        const f32 scale{camera.distance * pan_speed};
        camera.pan(-delta.x * scale, delta.y * scale);
    }
    else if (input.middle || (input.left && input.alt))
    {
        camera.orbit(-delta.x * orbit_speed, -delta.y * orbit_speed);
    }
    if (input.wheel != 0.f)
    {
        camera.zoom(input.wheel);
    }
}

auto draw_viewport_panel(model::EditorState &state) -> void
{
    const math::v2 available{ui::content_size()};
    const math::v2 size{.x = std::floor(available.x), .y = std::floor(available.y)};
    if (size.x < 1.f || size.y < 1.f)
    {
        return;
    }
    model::ViewLayout &layout{state.viewport.layout};
    const Area panel{.origin = ui::content_origin(), .size = size};
    if (!layout.maximized)
    {
        draw_splitters(layout, panel);
    }
    const auto rects{model::view_rects(layout, size)};
    std::optional<u32> toggled;
    for (u32 i{0}; i < model::view_count; ++i)
    {
        const std::optional<model::ViewRect> &rect{rects[i]};
        if (!rect || rect->size.x < 1.f || rect->size.y < 1.f)
        {
            continue;
        }
        const Area area{
            .origin = {.x = panel.origin.x + rect->min.x, .y = panel.origin.y + rect->min.y}, .size = rect->size};
        if (draw_view(state, i, area, i == layout.maximized.value_or(0)))
        {
            toggled = i;
        }
    }
    if (toggled)
    {
        model::toggle_maximized(layout, *toggled);
    }
}

}
