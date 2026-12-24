// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Viewport.h"

#include "Gizmo.h"
#include "Model/GizmoDrag.h"
#include "Model/PrefabEditing.h"
#include "Model/ProjectActions.h"
#include "Model/SceneMarkers.h"
#include "Model/ViewMath.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <cmath>
#include <format>
#include <optional>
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

constexpr const char *canvas_id{"##viewport"};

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

auto draw_gizmo(model::EditorState &state, const math::v2 origin, const math::v2 size, const bool is_snapping) -> void
{
    const model::Scene *const scene{model::active_scene(state)};
    const std::optional<model::Guid> target{model::gizmo_target(state)};
    if (scene == nullptr || !target)
    {
        model::end_gizmo_drag(state);
        return;
    }
    model::GizmoState &gizmo{state.gizmo};
    // A turn adds up in the matrix, so it gets its own one back. The others start from where the part is.
    math::m4x4 matrix{
        gizmo.drag && gizmo.operation == model::GizmoOperation::rotate ? gizmo.drag->matrix
                                                                       : model::gizmo_matrix(*scene, *target)};
    const ui::GizmoView view{
        .origin = origin,
        .size = size,
        .view = state.camera.view(),
        .projection = state.camera.gizmo_projection(size.x / size.y)};
    const ui::GizmoResult result{ui::gizmo(
        canvas_id,
        view,
        to_ui(gizmo.operation),
        gizmo.space == model::GizmoSpace::world ? ui::GizmoSpace::world : ui::GizmoSpace::local,
        matrix)};
    if (!result.is_dragged)
    {
        model::end_gizmo_drag(state);
        return;
    }
    if (!gizmo.drag)
    {
        model::begin_gizmo_drag(state);
    }
    model::update_gizmo_drag(state, matrix, is_snapping);
}

// The bar of the prefab that is edited.
auto draw_prefab_buttons(model::EditorState &state, const std::string_view name) -> void
{
    ui::same_line();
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

auto draw_toolbar(model::EditorState &state, const math::v2 origin) -> void
{
    model::GizmoState &gizmo{state.gizmo};
    constexpr f32 margin{8.f};
    ui::begin_overlay({.x = origin.x + margin, .y = origin.y + margin});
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
    if (const model::Prefab *const prefab{model::opened_prefab(state)})
    {
        draw_prefab_buttons(state, prefab->name);
    }
    ui::end_overlay();
}

}

auto viewport_lines(const model::EditorState &state, const math::v2 size) -> std::vector<ui::CanvasLine>
{
    std::vector<ui::CanvasLine> lines;
    if (size.x <= 0.f || size.y <= 0.f)
    {
        return lines;
    }
    const model::EditorCamera &camera{state.camera};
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
    // The ground (y = 0): every tenth line brighter, the X axis red and the Z axis blue.
    constexpr f32 extent{static_cast<f32>(grid_extent)};
    for (s32 i{-grid_extent}; i <= grid_extent; ++i)
    {
        const f32 at{static_cast<f32>(i)};
        const ui::Color color{i % grid_major_step == 0 ? ui::Color::grid_major : ui::Color::grid};
        add({.x = at, .y = 0.f, .z = -extent}, {.x = at, .y = 0.f, .z = extent}, i == 0 ? ui::Color::axis_z : color);
        add({.x = -extent, .y = 0.f, .z = at}, {.x = extent, .y = 0.f, .z = at}, i == 0 ? ui::Color::axis_x : color);
    }
    if (const model::Scene *const scene{model::active_scene(state)})
    {
        for (const auto &[a, b, is_selected] : model::scene_markers(*scene, state.selection, camera.position()))
        {
            add(a, b, is_selected ? ui::Color::accent : ui::Color::text);
        }
    }
    return lines;
}

auto apply_camera_input(model::EditorCamera &camera, const ui::CanvasInput &input, const f32 seconds) -> void
{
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
    model::ViewportState &viewport{state.viewport};
    viewport.is_visible = true;
    viewport.wanted_size = {.x = static_cast<u32>(size.x), .y = static_cast<u32>(size.y)};
    const math::v2 origin{ui::content_origin()};
    const ui::CanvasInput input{ui::canvas(canvas_id, viewport.surface, size, viewport_lines(state, size))};
    // Where it was when the picture and the lines were made.
    draw_gizmo(state, origin, size, input.ctrl);
    draw_toolbar(state, origin);
    apply_camera_input(state.camera, input, ui::frame_time());
}

}
