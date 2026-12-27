// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "SceneMarkers.h"

#include "EngineAPI/RenderComponents.h"
#include "PartComponents.h"
#include "Utilities/Math.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace primal::editor::model
{
namespace
{

constexpr f32 symbol_size{0.03f};  // of the distance to the eye
constexpr f32 symbol_width{0.02f}; // of the width that an orthographic view shows
constexpr u32 circle_segments{24};

auto along(const math::v3 &from, const math::v3 &direction, const f32 distance) -> math::v3
{
    return {
        .x = from.x + direction.x * distance,
        .y = from.y + direction.y * distance,
        .z = from.z + direction.z * distance};
}

auto unit(const f32 x, const f32 y, const f32 z) -> math::v3
{
    const f32 length{std::sqrt(x * x + y * y + z * z)};
    return length > 0.f ? math::v3{.x = x / length, .y = y / length, .z = z / length} : math::v3{};
}

// Draws in the part's own axes. A scale doesn't change a light or a camera.
struct Pen
{
    std::vector<MarkerLine> &lines;
    Guid part{};
    math::v3 position{};
    math::v3 right{};
    math::v3 up{};
    math::v3 front{};
    bool is_selected{false};

    [[nodiscard]] auto point(const f32 x, const f32 y, const f32 z) const -> math::v3
    {
        return along(along(along(position, right, x), up, y), front, z);
    }
    auto line(const math::v3 &a, const math::v3 &b) const -> void
    {
        lines.push_back({.part = part, .a = a, .b = b, .is_selected = is_selected});
    }
    // Around the center, through both directions' ends.
    auto circle(const math::v3 &center, const math::v3 &u, const math::v3 &v, const f32 radius) const -> void
    {
        math::v3 last{along(center, u, radius)};
        for (u32 i{1}; i <= circle_segments; ++i)
        {
            const f32 angle{math::two_pi * static_cast<f32>(i) / static_cast<f32>(circle_segments)};
            const math::v3 next{along(along(center, u, radius * std::cos(angle)), v, radius * std::sin(angle))};
            line(last, next);
            last = next;
        }
    }
    auto sphere(const f32 radius) const -> void
    {
        circle(position, right, up, radius);
        circle(position, up, front, radius);
        circle(position, front, right, radius);
    }
    // From the position along the front; `radius` at its end.
    auto cone(const f32 length, const f32 radius) const -> void
    {
        circle(along(position, front, length), right, up, radius);
        for (const auto &[x, y] : {std::array{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}})
        {
            line(position, point(x * radius, y * radius, length));
        }
    }
    // Between two rectangles with these half sizes, as a camera's view.
    auto frustum(const math::v2 near_size, const f32 near_z, const math::v2 far_size, const f32 far_z) const -> void
    {
        constexpr std::array<std::array<f32, 2>, 4> corners{{{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}}};
        for (size_t i{0}; i < corners.size(); ++i)
        {
            const auto [x, y]{corners[i]};
            const auto [next_x, next_y]{corners[(i + 1) % corners.size()]};
            const math::v3 near_corner{point(x * near_size.x, y * near_size.y, near_z)};
            const math::v3 far_corner{point(x * far_size.x, y * far_size.y, far_z)};
            line(near_corner, far_corner);
            line(near_corner, point(next_x * near_size.x, next_y * near_size.y, near_z));
            line(far_corner, point(next_x * far_size.x, next_y * far_size.y, far_z));
        }
    }
};

auto draw_spot_cone(const Pen &pen, const render::SpotLight &light) -> void
{
    // The angle is the full one. Wider than this, the circle would be far away.
    const f32 half_angle{std::clamp(light.penumbra * 0.5f, 0.f, 1.5f)};
    pen.cone(light.range * std::cos(half_angle), light.range * std::sin(half_angle));
}

auto draw_camera(const Pen &pen, const render::Camera &camera, const f32 size) -> void
{
    pen.frustum({.x = size, .y = size * 0.7f}, -size, {.x = size, .y = size * 0.7f}, size);
    pen.frustum({}, size, {.x = size * 0.8f, .y = size * 0.6f}, size * 1.8f);
    if (!pen.is_selected)
    {
        return;
    }
    if (camera.projection == render::Projection::orthographic)
    {
        const math::v2 half{.x = camera.view_width * 0.5f, .y = camera.view_height * 0.5f};
        pen.frustum(half, camera.near_z, half, camera.far_z);
        return;
    }
    const f32 slope{std::tan(camera.field_of_view * math::pi * 0.5f)};
    const auto half_at{[&](const f32 z) -> math::v2 { return {.x = slope * z * camera.aspect_ratio, .y = slope * z}; }};
    pen.frustum(half_at(camera.near_z), camera.near_z, half_at(camera.far_z), camera.far_z);
}

// With the part's scale and shear, as its mesh would have them.
auto draw_box(const Pen &pen, const math::m4x4 &world) -> void
{
    const auto corner{
        [&](const u32 index) -> math::v3
        {
            const f32 x{(index & 1u) != 0 ? 0.5f : -0.5f};
            const f32 y{(index & 2u) != 0 ? 0.5f : -0.5f};
            const f32 z{(index & 4u) != 0 ? 0.5f : -0.5f};
            return {
                .x = x * world._11 + y * world._21 + z * world._31 + world._41,
                .y = x * world._12 + y * world._22 + z * world._32 + world._42,
                .z = x * world._13 + y * world._23 + z * world._33 + world._43};
        }};
    for (u32 from{0}; from < 8; ++from)
    {
        for (const u32 axis : {1u, 2u, 4u})
        {
            if ((from & axis) == 0)
            {
                pen.line(corner(from), corner(from | axis));
            }
        }
    }
}

auto draw_part(const Pen &pen, const Actor &actor, const Part &part, const f32 size) -> void
{
    if (component_of<render::DirectionalLight>(actor, part))
    {
        pen.circle(pen.position, pen.right, pen.up, size);
        for (const auto &[x, y] : {std::array{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}, {0.f, 0.f}})
        {
            pen.line(pen.point(x * size, y * size, 0.f), pen.point(x * size, y * size, 3.f * size));
        }
    }
    if (const auto light{component_of<render::PointLight>(actor, part)})
    {
        pen.sphere(size);
        if (pen.is_selected)
        {
            pen.sphere(light->range);
        }
    }
    if (const auto light{component_of<render::SpotLight>(actor, part)})
    {
        pen.cone(2.f * size, size);
        if (pen.is_selected)
        {
            draw_spot_cone(pen, *light);
        }
    }
    if (component_of<render::AmbientLight>(actor, part))
    {
        pen.circle(pen.position, pen.right, pen.front, size);
        pen.circle(pen.position, pen.right, pen.front, size * 0.5f);
    }
    if (const auto camera{component_of<render::Camera>(actor, part)})
    {
        draw_camera(pen, *camera, size);
    }
}

}

auto scene_markers(
    const Scene &scene,
    const Selection &selection,
    const EditorCamera &camera,
    const shown_meshes &meshes) -> std::vector<MarkerLine>
{
    std::vector<MarkerLine> lines;
    const math::v3 eye{camera.position()};
    for (const Actor &actor : scene.actors)
    {
        for (const Part &part : actor.parts)
        {
            const math::m4x4 world{world_matrix(scene, part.guid)};
            const math::v3 position{.x = world._41, .y = world._42, .z = world._43};
            const f32 size{
                is_orthographic(camera.kind)
                    ? camera.view_width * symbol_width
                    : std::hypot(position.x - eye.x, position.y - eye.y, position.z - eye.z) * symbol_size};
            const bool is_root{!part.parent.is_valid()};
            const Pen pen{
                .lines = lines,
                .part = part.guid,
                .position = position,
                .right = unit(world._11, world._12, world._13),
                .up = unit(world._21, world._22, world._23),
                .front = unit(world._31, world._32, world._33),
                .is_selected =
                    contains(selection, select_part(actor.guid, part.guid)) ||
                    (is_root && (contains(selection, select_actor(actor.guid)) ||
                                 (selection.kind == SelectionKind::behavior && selection.actor == actor.guid)))};
            draw_part(pen, actor, part, size);
            const auto mesh{component_of<render::MeshRenderer>(actor, part)};
            if (mesh && mesh->visible && !meshes.contains(mesh_of(part)) && is_enabled_in_scene(scene, actor, part))
            {
                draw_box(pen, world);
            }
        }
    }
    return lines;
}

}
