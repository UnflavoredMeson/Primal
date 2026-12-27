// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ViewportState.h"

#include "EditorState.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace primal::editor::model
{
namespace
{

// From the middle of a cube that is one meter wide to its corner. Nothing knows the size of a mesh yet.
constexpr f32 part_radius{0.87f};

struct Sphere
{
    math::v3 center;
    f32 radius;
};

auto sphere_of(const Scene &scene, const Guid &part) -> Sphere
{
    const math::m4x4 world{world_matrix(scene, part)};
    const f32 scale{std::max(
        {std::hypot(world._11, world._12, world._13),
         std::hypot(world._21, world._22, world._23),
         std::hypot(world._31, world._32, world._33)})};
    return {.center = {.x = world._41, .y = world._42, .z = world._43}, .radius = part_radius * scale};
}

auto sphere_around(const std::vector<Sphere> &spheres) -> Sphere
{
    constexpr f32 far{std::numeric_limits<f32>::max()};
    math::v3 low{.x = far, .y = far, .z = far};
    math::v3 high{.x = -far, .y = -far, .z = -far};
    for (const Sphere &sphere : spheres)
    {
        const math::v3 &c{sphere.center};
        low = {.x = std::min(low.x, c.x), .y = std::min(low.y, c.y), .z = std::min(low.z, c.z)};
        high = {.x = std::max(high.x, c.x), .y = std::max(high.y, c.y), .z = std::max(high.z, c.z)};
    }
    Sphere all{
        .center = {.x = (low.x + high.x) * 0.5f, .y = (low.y + high.y) * 0.5f, .z = (low.z + high.z) * 0.5f},
        .radius = 0.f};
    for (const auto &[center, radius] : spheres)
    {
        const f32 distance{std::hypot(center.x - all.center.x, center.y - all.center.y, center.z - all.center.z)};
        all.radius = std::max(all.radius, distance + radius);
    }
    return all;
}

}

ViewportState::ViewportState() noexcept
{
    reset_cameras(*this);
}

auto active_view(const ViewportState &viewport) -> u32
{
    return viewport.layout.maximized.value_or(viewport.last_active);
}

auto active_camera(ViewportState &viewport) -> EditorCamera &
{
    return viewport.views.at(active_view(viewport)).camera;
}

auto active_camera(const ViewportState &viewport) -> const EditorCamera &
{
    return viewport.views.at(active_view(viewport)).camera;
}

auto is_any_view_visible(const ViewportState &viewport) -> bool
{
    return std::ranges::any_of(viewport.views, &ViewState::is_visible);
}

auto aspect_ratio_of(const ViewState &view) -> f32
{
    const math::u32v2 size{view.wanted_size};
    return size.x > 0 && size.y > 0 ? static_cast<f32>(size.x) / static_cast<f32>(size.y) : 1.f;
}

auto set_view_kind(ViewportState &viewport, const u32 view, const ViewKind kind) -> void
{
    ViewState &changed{viewport.views.at(view)};
    changed.camera.set_kind(kind, aspect_ratio_of(changed));
    viewport.layout.kinds.at(view) = kind;
}

auto turn_view(ViewportState &viewport, const u32 view, const math::m4x4 &view_matrix) -> void
{
    EditorCamera &camera{viewport.views.at(view).camera};
    camera.set_view_rotation(view_matrix);
    if (camera.kind != ViewKind::user)
    {
        viewport.layout.kinds.at(view) = camera.kind;
    }
}

auto restore_layout(ViewportState &viewport, const ViewLayout &layout) -> void
{
    viewport.layout = layout;
    reset_cameras(viewport);
}

auto set_fly_speed(ViewportState &viewport, const f32 speed) -> void
{
    for (ViewState &view : viewport.views)
    {
        view.camera.set_fly_speed(speed);
    }
}

auto reset_cameras(ViewportState &viewport) -> void
{
    for (u32 i{0}; i < view_count; ++i)
    {
        EditorCamera camera{};
        camera.set_kind(viewport.layout.kinds[i], 1.f);
        camera.view_width = EditorCamera{}.view_width;
        camera.fly_speed = viewport.views[i].camera.fly_speed;
        viewport.views[i].camera = camera;
    }
}

auto cameras_of(const ViewportState &viewport) -> view_cameras
{
    view_cameras cameras{};
    std::ranges::transform(viewport.views, cameras.begin(), &ViewState::camera);
    return cameras;
}

auto set_cameras(ViewportState &viewport, const view_cameras &cameras) -> void
{
    for (u32 i{0}; i < view_count; ++i)
    {
        EditorCamera &camera{viewport.views[i].camera};
        const f32 fly_speed{camera.fly_speed};
        camera = cameras[i];
        camera.fly_speed = fly_speed;
        if (camera.kind != ViewKind::user)
        {
            viewport.layout.kinds[i] = camera.kind;
        }
    }
}

auto frame_selected(EditorState &state) -> void
{
    const Scene *const scene{active_scene(state)};
    if (scene == nullptr)
    {
        return;
    }
    const Selection &selection{state.selection};
    std::vector<Sphere> spheres;
    for (const Actor &actor : scene->actors)
    {
        const bool is_whole{
            contains(selection, select_actor(actor.guid)) ||
            (selection.kind == SelectionKind::behavior && selection.actor == actor.guid)};
        for (const Part &part : actor.parts)
        {
            if (is_whole || contains(selection, select_part(actor.guid, part.guid)))
            {
                spheres.push_back(sphere_of(*scene, part.guid));
            }
        }
    }
    if (spheres.empty())
    {
        return;
    }
    const auto [center, radius]{sphere_around(spheres)};
    ViewState &view{state.viewport.views.at(active_view(state.viewport))};
    view.camera.frame(center, radius, aspect_ratio_of(view));
}

}
