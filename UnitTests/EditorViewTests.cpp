// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PrimitiveTypes.h"
#include "Model/EditorCamera.h"
#include "Model/EditorSettings.h"
#include "Model/ViewLayout.h"
#include "Model/ViewportState.h"
#include "TestFolder.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <string_view>

using namespace primal;

// The views' cameras and the layout of the four views.

namespace
{

namespace model = editor::model;
using model::ViewKind;

auto check_near(const math::v3 a, const math::v3 b, const f32 tolerance = 1e-3f) -> void
{
    CHECK(std::abs(a.x - b.x) <= tolerance);
    CHECK(std::abs(a.y - b.y) <= tolerance);
    CHECK(std::abs(a.z - b.z) <= tolerance);
}

auto camera_of(const ViewKind kind, const f32 aspect_ratio = 1.f) -> model::EditorCamera
{
    model::EditorCamera camera{};
    camera.set_kind(kind, aspect_ratio);
    return camera;
}

auto clip_of(const model::EditorCamera &camera, const math::m4x4 &projection, const math::v3 point) -> math::v4
{
    using namespace math;
    return to_v4(transform3(load(point), mul(load(camera.view()), load(projection))));
}

auto view_looking(const math::v3 front, const math::v3 up) -> math::m4x4
{
    math::m4x4 view{};
    math::store(view, math::look_to_rh(math::load(math::v3{}), math::load(front), math::load(up)));
    return view;
}

auto rect_of(const model::ViewLayout &layout, const math::v2 size, const u32 view) -> model::ViewRect
{
    const auto rect{model::view_rects(layout, size)[view]};
    REQUIRE(rect.has_value());
    return rect.value_or(model::ViewRect{});
}

}

TEST_SUITE_BEGIN("editor_views");

TEST_CASE("camera: each axis kind looks along its axis, with that way up")
{
    struct Expected
    {
        ViewKind kind;
        math::v3 front;
        math::v3 up;
        math::v3 right;
    };
    constexpr std::array table{
        Expected{.kind = ViewKind::top, .front = {.y = -1.f}, .up = {.z = -1.f}, .right = {.x = 1.f}},
        Expected{.kind = ViewKind::bottom, .front = {.y = 1.f}, .up = {.z = 1.f}, .right = {.x = 1.f}},
        Expected{.kind = ViewKind::front, .front = {.z = -1.f}, .up = {.y = 1.f}, .right = {.x = 1.f}},
        Expected{.kind = ViewKind::back, .front = {.z = 1.f}, .up = {.y = 1.f}, .right = {.x = -1.f}},
        Expected{.kind = ViewKind::left, .front = {.x = 1.f}, .up = {.y = 1.f}, .right = {.z = 1.f}},
        Expected{.kind = ViewKind::right, .front = {.x = -1.f}, .up = {.y = 1.f}, .right = {.z = -1.f}},
    };
    for (const Expected &expected : table)
    {
        CAPTURE(model::view_kind_name(expected.kind));
        const model::EditorCamera camera{camera_of(expected.kind)};
        CHECK(camera.kind == expected.kind);
        CHECK(model::is_orthographic(camera.kind));
        check_near(camera.front(), expected.front);
        check_near(camera.up(), expected.up);
        check_near(camera.right(), expected.right);
    }
    CHECK_FALSE(model::is_orthographic(ViewKind::perspective));
    CHECK(model::is_orthographic(ViewKind::user));
    CHECK(model::view_kind_name(ViewKind::perspective) == "Perspective");
    CHECK(model::view_kind_name(ViewKind::left) == "Left");
    CHECK(model::view_kind_name(ViewKind::user) == "User");
}

TEST_CASE("camera: the gizmo's projection has the same x and y, with the depth the other way round")
{
    constexpr f32 aspect{16.f / 9.f};
    for (const ViewKind kind : {ViewKind::perspective, ViewKind::top})
    {
        model::EditorCamera camera{camera_of(kind, aspect)};
        camera.focus = {.x = 1.f, .y = 0.f, .z = -2.f};
        const math::v3 point{.x = 1.5f, .y = 0.5f, .z = -1.f};
        const math::v4 a{clip_of(camera, camera.projection(aspect), point)};
        const math::v4 b{clip_of(camera, camera.gizmo_projection(aspect), point)};
        CHECK(a.x / a.w == doctest::Approx(b.x / b.w));
        CHECK(a.y / a.w == doctest::Approx(b.y / b.w));
        CHECK((a.w == doctest::Approx(1.f)) == model::is_orthographic(kind));
        // Nearer is a larger depth for the renderer and a smaller one for the gizmo.
        const math::v3 front{camera.front()};
        const math::v3 nearer{.x = point.x - front.x, .y = point.y - front.y, .z = point.z - front.z};
        const math::v4 c{clip_of(camera, camera.projection(aspect), nearer)};
        const math::v4 d{clip_of(camera, camera.gizmo_projection(aspect), nearer)};
        CHECK(c.z / c.w > a.z / a.w);
        CHECK(d.z / d.w < b.z / b.w);
    }
}

TEST_CASE("camera: an orthographic one shows its width, and stands before the scene")
{
    model::EditorCamera camera{camera_of(ViewKind::top)};
    camera.focus = {.x = 1.f, .y = 2.f, .z = 3.f};
    camera.view_width = 8.f;
    check_near(camera.position(), {.x = 1.f, .y = 2.f + camera.far_z * 0.5f, .z = 3.f});
    // The right edge, and the top one at half the width.
    CHECK(clip_of(camera, camera.projection(2.f), {.x = 5.f, .y = 2.f, .z = 3.f}).x == doctest::Approx(1.f));
    CHECK(clip_of(camera, camera.projection(2.f), {.x = 1.f, .y = 2.f, .z = 1.f}).y == doctest::Approx(1.f));
}

TEST_CASE("camera: an axis view shows what the perspective one did, and back restores that")
{
    model::EditorCamera camera{};
    camera.orbit(0.6f, 0.2f);
    camera.focus = {.x = 4.f, .y = 5.f, .z = 6.f};
    const model::EditorCamera before{camera};
    camera.set_kind(ViewKind::front, 2.f);
    const f32 width{camera.view_width};
    CHECK(width == doctest::Approx(2.f * 10.f * std::tan(0.125f * math::pi) * 2.f));
    camera.set_kind(ViewKind::left, 1.f);
    CHECK(camera.view_width == width);
    check_near(camera.focus, before.focus);
    camera.set_kind(ViewKind::perspective, 1.f);
    CHECK(camera.kind == ViewKind::perspective);
    check_near(camera.front(), before.front());
    check_near(camera.up(), before.up());
    CHECK(camera.distance == before.distance);

    // User keeps looking the same way.
    camera.set_kind(ViewKind::user, 1.f);
    check_near(camera.front(), before.front());
}

TEST_CASE("camera: orbiting an axis view makes it User, by nothing doesn't")
{
    model::EditorCamera camera{camera_of(ViewKind::top)};
    const f32 width{camera.view_width};
    camera.orbit(0.f, 0.f);
    CHECK(camera.kind == ViewKind::top);
    camera.orbit(0.f, -0.005f); // it can't go over the top
    check_near(camera.front(), {.y = -1.f});
    camera.orbit(0.01f, 0.01f);
    CHECK(camera.kind == ViewKind::user);
    CHECK(camera.view_width == width);
    check_near(camera.up(), {.z = -1.f}, 0.05f);
    CHECK(camera.front().y > -1.f + 1e-6f);
    camera.orbit(0.f, 0.5f);
    CHECK(camera.up().y > 0.f);
}

TEST_CASE("camera: orbiting for a long time doesn't tilt it")
{
    model::EditorCamera camera{};
    for (u32 i{0}; i < 100'000; ++i)
    {
        camera.orbit(0.013f, i % 200 < 100 ? 0.007f : -0.007f);
    }
    CHECK(std::abs(camera.right().y) < 1e-3f);
    CHECK(camera.up().y > 0.f);
}

TEST_CASE("camera: looking and flying are for perspective only")
{
    model::EditorCamera camera{camera_of(ViewKind::front)};
    camera.look(0.3f, 0.3f);
    camera.fly({.x = 1.f, .y = 1.f, .z = 1.f}, 1.f);
    CHECK(camera.kind == ViewKind::front);
    check_near(camera.focus, {});
    check_near(camera.front(), {.z = -1.f});
}

TEST_CASE("camera: the wheel keeps the point under the mouse in an orthographic view")
{
    constexpr f32 aspect{1.5f};
    model::EditorCamera camera{camera_of(ViewKind::front, aspect)};
    camera.focus = {.x = 1.f, .y = 2.f, .z = 3.f};
    camera.view_width = 10.f;
    const math::v2 mouse{.x = 0.5f, .y = -0.25f};
    const math::v3 point{.x = 1.f + 2.5f, .y = 2.f - 10.f / aspect * 0.125f, .z = 3.f};
    const auto check_under_mouse{[&]
                                 {
                                     const math::v4 clip{clip_of(camera, camera.projection(aspect), point)};
                                     CHECK(std::abs(clip.x - mouse.x) < 1e-3f);
                                     CHECK(std::abs(clip.y - mouse.y) < 1e-3f);
                                 }};
    check_under_mouse();
    camera.zoom_at(2.f, mouse, aspect);
    CHECK(camera.view_width == doctest::Approx(8.1f));
    check_under_mouse();
    camera.zoom_at(-3.f, mouse, aspect);
    check_under_mouse();

    camera.zoom_at(-1000.f, mouse, aspect);
    CHECK(camera.view_width == doctest::Approx(100'000.f));
    camera.zoom_at(1000.f, mouse, aspect);
    CHECK(camera.view_width == doctest::Approx(0.01f));

    // Perspective comes closer to the focus.
    model::EditorCamera perspective{};
    perspective.zoom_at(1.f, mouse, aspect);
    CHECK(perspective.distance == doctest::Approx(9.f));
    check_near(perspective.focus, {});
}

TEST_CASE("camera: framing fits a sphere into both directions")
{
    model::EditorCamera camera{camera_of(ViewKind::front)};
    camera.frame({.x = 1.f}, 2.f, 2.f);
    CHECK(camera.view_width / 2.f == doctest::Approx(4.4f)); // the height is the smaller side
    camera.frame({.x = 1.f}, 2.f, 0.5f);
    CHECK(camera.view_width == doctest::Approx(4.4f));
    check_near(camera.focus, {.x = 1.f});

    // In a view that is higher than wide, the width is what counts.
    for (const f32 aspect : {2.f, 0.5f})
    {
        CAPTURE(aspect);
        model::EditorCamera perspective{};
        perspective.frame({.x = 1.f}, 2.f, aspect);
        const f32 half_height{perspective.field_of_view * math::pi * 0.5f};
        const f32 half_angle{std::min(half_height, std::atan(std::tan(half_height) * aspect))};
        CHECK(perspective.distance * std::sin(half_angle) >= 2.f);
        CHECK(perspective.distance * std::sin(half_angle) < 2.5f);
    }
}

TEST_CASE("camera: the view cube's matrix turns it around its focus")
{
    const math::m4x4 front_view{view_looking({.z = -1.f}, {.y = 1.f})};
    model::EditorCamera top{camera_of(ViewKind::top)};
    top.focus = {.x = 1.f, .y = 2.f, .z = 3.f};
    top.set_view_rotation(front_view);
    CHECK(top.kind == ViewKind::front);
    check_near(top.focus, {.x = 1.f, .y = 2.f, .z = 3.f});

    model::EditorCamera perspective{};
    perspective.set_view_rotation(front_view);
    CHECK(perspective.kind == ViewKind::perspective);
    check_near(perspective.front(), {.z = -1.f});
    check_near(perspective.up(), {.y = 1.f});

    // ImGuizmo's turn ends a little before the face.
    model::EditorCamera near_front{camera_of(ViewKind::top)};
    near_front.set_view_rotation(
        view_looking({.x = 2.5e-4f, .y = -2.5e-4f, .z = -1.f}, {.x = 0.f, .y = 1.f, .z = 2.5e-4f}));
    CHECK(near_front.kind == ViewKind::front);
    check_near(near_front.front(), {.z = -1.f}, 1e-6f);

    model::EditorCamera off{camera_of(ViewKind::top)};
    off.set_view_rotation(view_looking({.x = 0.01f, .y = 0.f, .z = -1.f}, {.y = 1.f}));
    CHECK(off.kind == ViewKind::user);
}

TEST_CASE("layout: the four views fill the area, with a gap between them")
{
    const model::ViewLayout layout{};
    const math::v2 size{.x = 801.f, .y = 601.f};
    const std::array rects{
        rect_of(layout, size, 0), rect_of(layout, size, 1), rect_of(layout, size, 2), rect_of(layout, size, 3)};
    CHECK(rects[0].min.x == 0.f);
    CHECK(rects[0].min.y == 0.f);
    CHECK(rects[0].size.x == 400.f);
    CHECK(rects[0].size.y == 300.f);
    CHECK(rects[1].min.x == 401.f);
    CHECK(rects[1].min.y == 0.f);
    CHECK(rects[2].min.x == 0.f);
    CHECK(rects[2].min.y == 301.f);
    CHECK(rects[3].min.x + rects[3].size.x == size.x);
    CHECK(rects[3].min.y + rects[3].size.y == size.y);
}

TEST_CASE("layout: the views are whole pixels, at least 64, wherever the splitter is")
{
    for (const f32 extent : {129.f, 200.f, 333.f, 1919.f})
    {
        for (const f32 fraction : {-1.f, 0.f, 0.01f, 0.31f, 0.5f, 0.777f, 0.99f, 2.f})
        {
            const model::ViewLayout layout{.split_x = fraction, .split_y = fraction};
            for (u32 view{0}; view < model::view_count; ++view)
            {
                const model::ViewRect rect{rect_of(layout, {.x = extent, .y = extent}, view)};
                CHECK(rect.size.x >= model::min_view_pixels);
                CHECK(rect.size.y >= model::min_view_pixels);
                CHECK(rect.size.x == std::floor(rect.size.x));
                CHECK(rect.min.y == std::floor(rect.min.y));
            }
        }
    }
    // Too small for that: halves.
    const model::ViewRect small{rect_of({.split_x = 0.1f, .split_y = 0.9f}, {.x = 101.f, .y = 101.f}, 0)};
    CHECK(small.size.x == 50.f);
    CHECK(small.size.y == 50.f);
    CHECK(model::clamp_split(std::numeric_limits<f32>::quiet_NaN(), 400.f) == 0.5f);
    CHECK(model::clamp_split(0.3f, 400.f) == 0.3f);
    // No area gives no negative size.
    CHECK(rect_of({}, {}, 3).size.x >= 0.f);
}

TEST_CASE("layout: a maximized view is the only one, and fills the area")
{
    model::ViewLayout layout{};
    const math::v2 size{.x = 300.f, .y = 200.f};
    CHECK(model::is_view_shown(layout, 0));
    model::toggle_maximized(layout, 2);
    const auto rects{model::view_rects(layout, size)};
    for (u32 view{0}; view < model::view_count; ++view)
    {
        CHECK(rects[view].has_value() == (view == 2));
        CHECK(model::is_view_shown(layout, view) == (view == 2));
    }
    CHECK(rect_of(layout, size, 2).size.x == 300.f);
    CHECK(rect_of(layout, size, 2).size.y == 200.f);
    model::toggle_maximized(layout, 1);
    CHECK(layout.maximized == 1u);
    model::toggle_maximized(layout, 1);
    CHECK_FALSE(layout.maximized.has_value());
}

TEST_CASE("layout: it comes back from the settings, and bad values give the defaults")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "settings.json"};
    model::EditorSettings settings{};
    settings.layout = {
        .split_x = 0.3f,
        .split_y = 0.7f,
        .maximized = 1u,
        .kinds = {ViewKind::front, ViewKind::right, ViewKind::bottom, ViewKind::perspective}};
    model::save_settings(file, settings);
    CHECK(model::load_settings(file) == settings);
    settings.layout.maximized.reset();
    model::save_settings(file, settings);
    CHECK(model::load_settings(file) == settings);

    write_text(file, R"({"views": {"split": ["a", 0.2], "kinds": ["bottom", "sideways", 3, "user"], "maximized": 7}})");
    CHECK(
        model::load_settings(file).layout ==
        model::ViewLayout{
            .split_y = 0.2f, .kinds = {ViewKind::bottom, ViewKind::front, ViewKind::left, ViewKind::perspective}});
    for (const std::string_view bad :
         {R"({"views": 3})",
          R"({"views": {"split": [1.5, 0], "kinds": "top", "maximized": -1}})",
          R"({"views": {"split": [0.2], "maximized": 1.5}})"})
    {
        CAPTURE(bad);
        write_text(file, bad);
        const model::ViewLayout layout{model::load_settings(file).layout};
        CHECK(layout.split_y == 0.5f);
        CHECK_FALSE(layout.maximized.has_value());
        CHECK(layout.kinds == model::ViewLayout{}.kinds);
    }
}

TEST_CASE("viewport state: four views of the default kinds, one of them active")
{
    model::ViewportState viewport{};
    for (u32 i{0}; i < model::view_count; ++i)
    {
        CHECK(viewport.views[i].camera.kind == viewport.layout.kinds[i]);
        CHECK_FALSE(viewport.views[i].is_visible);
    }
    check_near(viewport.views[0].camera.front(), {.x = 0.f, .y = -1.f, .z = 0.f});
    CHECK(viewport.views[3].camera.kind == ViewKind::perspective);
    CHECK(model::active_view(viewport) == 3);
    viewport.last_active = 1;
    CHECK(&model::active_camera(viewport) == &viewport.views[1].camera);
    viewport.layout.maximized = 2; // the others aren't there
    CHECK(model::active_view(viewport) == 2);
    CHECK_FALSE(model::is_any_view_visible(viewport));
    viewport.views[2].is_visible = true;
    CHECK(model::is_any_view_visible(viewport));
}

TEST_CASE("viewport state: new cameras keep the kinds and the fly speed")
{
    model::ViewportState viewport{};
    model::set_view_kind(viewport, 0, ViewKind::bottom);
    CHECK(viewport.layout.kinds[0] == ViewKind::bottom);
    viewport.views[0].camera.pan(4.f, 2.f);
    viewport.views[0].camera.zoom(5.f);
    viewport.views[1].camera.orbit(0.3f, 0.3f);
    CHECK(viewport.views[1].camera.kind == ViewKind::user);
    model::set_fly_speed(viewport, 12.f);
    model::reset_cameras(viewport);
    CHECK(viewport.views[0].camera.kind == ViewKind::bottom);
    check_near(viewport.views[0].camera.focus, {});
    CHECK(viewport.views[0].camera.view_width == model::EditorCamera{}.view_width);
    CHECK(viewport.views[1].camera.kind == ViewKind::front); // what was chosen last
    check_near(viewport.views[1].camera.front(), {.x = 0.f, .y = 0.f, .z = -1.f});
    for (const model::ViewState &view : viewport.views)
    {
        CHECK(view.camera.fly_speed == 12.f);
    }
}

TEST_CASE("viewport state: an axis that the view cube turned to counts as chosen")
{
    model::ViewportState viewport{};
    model::turn_view(viewport, 0, view_looking({.x = 0.6f, .y = -0.8f, .z = 0.f}, {.x = 0.8f, .y = 0.6f, .z = 0.f}));
    CHECK(viewport.views[0].camera.kind == ViewKind::user);
    CHECK(viewport.layout.kinds[0] == ViewKind::top);
    model::turn_view(viewport, 0, view_looking({.x = 0.f, .y = 0.f, .z = 1.f}, {.x = 0.f, .y = 1.f, .z = 0.f}));
    CHECK(viewport.views[0].camera.kind == ViewKind::back);
    CHECK(viewport.layout.kinds[0] == ViewKind::back);
    model::turn_view(viewport, 3, view_looking({.x = 1.f, .y = 0.f, .z = 0.f}, {.x = 0.f, .y = 1.f, .z = 0.f}));
    check_near(viewport.views[3].camera.front(), {.x = 1.f, .y = 0.f, .z = 0.f});
    CHECK(viewport.views[3].camera.kind == ViewKind::perspective);
    CHECK(viewport.layout.kinds[3] == ViewKind::perspective);
}

TEST_CASE("viewport state: a layout from the settings makes cameras of its kinds")
{
    model::ViewportState viewport{};
    model::set_fly_speed(viewport, 7.f);
    const model::ViewLayout layout{
        .split_x = 0.3f,
        .split_y = 0.6f,
        .maximized = 2u,
        .kinds = {ViewKind::perspective, ViewKind::back, ViewKind::bottom, ViewKind::right}};
    model::restore_layout(viewport, layout);
    CHECK(viewport.layout == layout);
    for (u32 i{0}; i < model::view_count; ++i)
    {
        CHECK(viewport.views[i].camera.kind == layout.kinds[i]);
        CHECK(viewport.views[i].camera.fly_speed == 7.f);
    }
    check_near(viewport.views[3].camera.front(), {.x = -1.f, .y = 0.f, .z = 0.f});
    CHECK(model::active_view(viewport) == 2);
}

TEST_SUITE_END();
