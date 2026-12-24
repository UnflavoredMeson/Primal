// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Viewport.h"

#include "Model/ViewMath.h"
#include "Theme.h"
#include "Widgets.h"

#include <cmath>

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

}

auto viewport_lines(const model::EditorCamera &camera, const math::v2 size) -> std::vector<ui::CanvasLine>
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
    // The ground (y = 0): every tenth line brighter, the X axis red and the Z axis blue.
    constexpr f32 extent{static_cast<f32>(grid_extent)};
    for (s32 i{-grid_extent}; i <= grid_extent; ++i)
    {
        const f32 at{static_cast<f32>(i)};
        const ui::Color color{i % grid_major_step == 0 ? ui::Color::grid_major : ui::Color::grid};
        add({.x = at, .y = 0.f, .z = -extent}, {.x = at, .y = 0.f, .z = extent}, i == 0 ? ui::Color::axis_z : color);
        add({.x = -extent, .y = 0.f, .z = at}, {.x = extent, .y = 0.f, .z = at}, i == 0 ? ui::Color::axis_x : color);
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
    const ui::CanvasInput input{ui::canvas("##viewport", viewport.surface, size, viewport_lines(state.camera, size))};
    apply_camera_input(state.camera, input, ui::frame_time());
}

}
