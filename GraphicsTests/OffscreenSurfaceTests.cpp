// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Content/ContentToEngine.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Readback.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Graphics/UiDrawData.h"
#include "TestContent.h"
#include "TestSession.h"
#include "Utilities/MathTypes.h"

#include <doctest.h>

#include <cstdlib>
#include <vector>

using namespace primal;

// Surfaces without a window (the editor's viewports): they render into their own texture, which a window's UI pass
// shows through UiDrawCommand::surface_id. Validation (and Vulkan's sync validation) must stay clean.

namespace
{

constexpr u32 frame_count{3};
constexpr u32 white{0xffff'ffff};

auto create_white_texture() -> id::id_type
{
    const std::vector<u8> blob{graphics_test::make_checkerboard_texture(4, false, white, white)};
    const id::id_type id{content::create_resource(blob.data(), content::AssetType::texture)};
    REQUIRE(id::is_valid(id));
    return id;
}

// A UI with one quad over (0, 0, w, h) that samples `surface_id` (or `texture_id` when surface_id is invalid).
struct QuadUi
{
    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> indices{0, 1, 2, 0, 2, 3};
    graphics::UiDrawCommand command{};
    graphics::UiDrawList list{};
    graphics::UiDrawData ui{};

    QuadUi(const f32 w, const f32 h, const id::id_type texture_id, const id::id_type surface_id, const u32 color)
    {
        vertices = {
            {.position = {.x = 0.f, .y = 0.f}, .uv = {.x = 0.f, .y = 0.f}, .color = color},
            {.position = {.x = w, .y = 0.f}, .uv = {.x = 1.f, .y = 0.f}, .color = color},
            {.position = {.x = w, .y = h}, .uv = {.x = 1.f, .y = 1.f}, .color = color},
            {.position = {.x = 0.f, .y = h}, .uv = {.x = 0.f, .y = 1.f}, .color = color},
        };
        command = {
            .clip_rect = {.x = 0.f, .y = 0.f, .z = w, .w = h},
            .texture_id = texture_id,
            .index_count = 6,
            .surface_id = surface_id};
        list = {.vertices = vertices, .indices = indices, .commands = {&command, 1}};
        ui = {.lists = {&list, 1}, .display_size = {.x = w, .y = h}};
    }
    QuadUi(const QuadUi &) = delete;
    auto operator=(const QuadUi &) -> QuadUi & = delete;
};

}

TEST_SUITE_BEGIN("offscreen surface");

TEST_CASE("create, render, resize, remove")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics::Surface surface{graphics::create_offscreen_surface(256, 128)};
    REQUIRE(surface.is_valid());
    CHECK(surface.width() == 256);
    CHECK(surface.height() == 128);
    CHECK(graphics::is_offscreen_surface(surface.get_id()));

    const auto render = [&](const u32 count)
    {
        for (u32 i{0}; i < count; ++i)
        {
            graphics_test::pump_events();
            const graphics::SurfaceFrame frame{.surface = surface};
            graphics::render_frame({&frame, 1});
        }
    };
    render(frame_count);
    surface.resize(64, 300);
    CHECK(surface.width() == 64);
    CHECK(surface.height() == 300);
    render(frame_count);

    graphics::remove_surface(surface.get_id());
    session.shutdown_and_check();
}

// A docked panel can be a few pixels wide: less than one tile of the light culling.
TEST_CASE("a camera's view smaller than a light culling tile")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Offscreen surface: tiny", 320, 240, true)};
    if (!session.is_running())
    {
        return;
    }
    const graphics::Surface offscreen{graphics::create_offscreen_surface(1, 1)};
    REQUIRE(offscreen.is_valid());
    constexpr math::u32v2 sizes[]{{.x = 1, .y = 1}, {.x = 10, .y = 40}, {.x = 200, .y = 3}, {.x = 31, .y = 31}};
    for (const math::u32v2 size : sizes)
    {
        offscreen.resize(size.x, size.y);
        for (u32 i{0}; i < frame_count; ++i)
        {
            graphics_test::pump_events();
            graphics::scene::prepare();
            const graphics::SurfaceFrame frame{
                .surface = offscreen, .info = {.camera_entity = id::id_type{view.camera_entity.get_id()}}};
            graphics::render_frame({&frame, 1});
        }
    }
    graphics::remove_surface(offscreen.get_id());
    session.shutdown_and_check();
}

TEST_CASE("shown in a window's UI")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    graphics_test::View &view{session.add_view("Offscreen surface: shown", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const graphics::Surface offscreen{graphics::create_offscreen_surface(160, 120)};
    REQUIRE(offscreen.is_valid());

    const QuadUi window_ui{320.f, 240.f, id::invalid_id, offscreen.get_id(), white};
    const auto render = [&](const u32 count, const bool resize)
    {
        for (u32 i{0}; i < count; ++i)
        {
            if (resize)
            {
                offscreen.resize(100 + i * 37, 80 + i * 11);
            }
            graphics_test::pump_events();
            const graphics::SurfaceFrame frames[]{
                {.surface = offscreen},
                {.surface = view.surface, .ui = &window_ui.ui},
            };
            graphics::render_frame(frames);
        }
    };
    render(5, false);
    render(4, true);

    graphics::remove_surface(offscreen.get_id());
    session.shutdown_and_check();
}

TEST_CASE("sampled before it renders")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Offscreen surface: later", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const graphics::Surface offscreen{graphics::create_offscreen_surface(160, 120)};
    const graphics::Surface never_rendered{graphics::create_offscreen_surface(32, 32)};
    REQUIRE(offscreen.is_valid());
    REQUIRE(never_rendered.is_valid());

    const QuadUi later_ui{320.f, 120.f, id::invalid_id, offscreen.get_id(), white};
    const QuadUi never_ui{160.f, 240.f, id::invalid_id, never_rendered.get_id(), white};
    const graphics::UiDrawList lists[]{later_ui.list, never_ui.list};
    const graphics::UiDrawData ui{.lists = lists, .display_size = {.x = 320.f, .y = 240.f}};
    for (u32 i{0}; i < 5; ++i)
    {
        graphics_test::pump_events();
        const graphics::SurfaceFrame frames[]{
            {.surface = view.surface, .ui = &ui},
            {.surface = offscreen},
        };
        graphics::render_frame(frames);
    }

    graphics::remove_surface(never_rendered.get_id());
    graphics::remove_surface(offscreen.get_id());
    session.shutdown_and_check();
}

TEST_CASE("removed while the UI names it")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Offscreen surface: removed", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};
    const graphics::Surface offscreen{graphics::create_offscreen_surface(64, 64)};
    REQUIRE(offscreen.is_valid());
    const id::id_type removed_id{offscreen.get_id()};
    graphics::remove_surface(offscreen.get_id());

    // A window surface naming itself is skipped like a removed one.
    const QuadUi removed_ui{320.f, 120.f, texture, removed_id, white};
    const QuadUi self_ui{320.f, 120.f, texture, id::id_type{view.surface.get_id()}, white};
    const graphics::UiDrawList lists[]{removed_ui.list, self_ui.list};
    const graphics::UiDrawData ui{.lists = lists, .display_size = {.x = 320.f, .y = 240.f}};
    for (u32 i{0}; i < frame_count; ++i)
    {
        graphics_test::pump_events();
        const graphics::SurfaceFrame frame{.surface = view.surface, .ui = &ui};
        graphics::render_frame({&frame, 1});
    }

    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("a window surface isn't offscreen")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Offscreen surface: window", 160, 120, false)};
    if (!session.is_running())
    {
        return;
    }
    CHECK_FALSE(graphics::is_offscreen_surface(view.surface.get_id()));
    session.shutdown_and_check();
}

TEST_CASE("readback of a UI quad")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};
    const graphics::Surface surface{graphics::create_offscreen_surface(64, 64)};
    REQUIRE(surface.is_valid());

    // R = 0xc0, G = 0x80, B = 0x40, A = 0xff (R in the low byte).
    const QuadUi ui{64.f, 64.f, texture, id::invalid_id, 0xff40'80c0};
    u32 calls{0};
    std::vector<u8> rgba;
    u32 width{0};
    u32 height{0};
    REQUIRE(
        graphics::request_readback(
            surface.get_id(),
            [&](const graphics::ReadbackImage &image)
            {
                ++calls;
                width = image.width;
                height = image.height;
                rgba = graphics::to_rgba8_srgb(image);
            }));
    for (u32 i{0}; i < graphics::frame_buffer_count + 1; ++i)
    {
        graphics_test::pump_events();
        const graphics::SurfaceFrame frame{.surface = surface, .ui = &ui.ui};
        graphics::render_frame({&frame, 1});
    }

    CHECK(calls == 1);
    CHECK(width == 64);
    CHECK(height == 64);
    REQUIRE(rgba.size() == 64 * 64 * 4);
    constexpr u8 expected[]{0xc0, 0x80, 0x40, 0xff};
    u32 wrong{0};
    for (size_t i{0}; i < rgba.size(); ++i)
    {
        wrong += std::abs(static_cast<s32>(rgba[i]) - static_cast<s32>(expected[i % 4])) > 1 ? 1 : 0;
    }
    CHECK(wrong == 0);

    graphics::remove_surface(surface.get_id());
    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("readback dropped with its surface")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Offscreen surface: readback dropped", 160, 120, false)};
    if (!session.is_running())
    {
        return;
    }
    const graphics::Surface surface{graphics::create_offscreen_surface(32, 32)};
    REQUIRE(surface.is_valid());
    u32 calls{0};
    REQUIRE(graphics::request_readback(surface.get_id(), [&](const graphics::ReadbackImage &) { ++calls; }));
    graphics::remove_surface(surface.get_id());

    // And one whose copy was recorded, removed before the GPU finished it.
    const graphics::Surface second{graphics::create_offscreen_surface(32, 32)};
    REQUIRE(second.is_valid());
    REQUIRE(graphics::request_readback(second.get_id(), [&](const graphics::ReadbackImage &) { ++calls; }));
    {
        const graphics::SurfaceFrame frame{.surface = second};
        graphics::render_frame({&frame, 1});
    }
    graphics::remove_surface(second.get_id());

    for (u32 i{0}; i < 4; ++i)
    {
        graphics_test::pump_events();
        const graphics::SurfaceFrame frame{.surface = view.surface};
        graphics::render_frame({&frame, 1});
    }
    CHECK(calls == 0);
    session.shutdown_and_check();
}

TEST_CASE("readback of a window surface is refused")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Offscreen surface: readback refused", 160, 120, false)};
    if (!session.is_running())
    {
        return;
    }
    CHECK_FALSE(graphics::request_readback(view.surface.get_id(), [](const graphics::ReadbackImage &) {}));
    session.shutdown_and_check();
}

TEST_CASE("a readback callback removes and resizes surfaces")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Offscreen surface: callback", 160, 120, false)};
    if (!session.is_running())
    {
        return;
    }
    graphics::Surface removed{graphics::create_offscreen_surface(32, 32)};
    const graphics::Surface resized{graphics::create_offscreen_surface(32, 32)};
    REQUIRE(removed.is_valid());
    REQUIRE(resized.is_valid());
    u32 calls{0};
    REQUIRE(
        graphics::request_readback(
            removed.get_id(),
            [&](const graphics::ReadbackImage &)
            {
                ++calls;
                graphics::remove_surface(removed.get_id());
                removed = {};
                resized.resize(48, 40);
            }));

    for (u32 i{0}; i < graphics::frame_buffer_count + 3; ++i)
    {
        graphics_test::pump_events();
        std::vector<graphics::SurfaceFrame> frames;
        if (removed.is_valid())
        {
            frames.push_back({.surface = removed});
        }
        frames.push_back({.surface = resized});
        frames.push_back({.surface = view.surface});
        graphics::render_frame(frames);
    }
    CHECK(calls == 1);
    CHECK(resized.width() == 48);

    graphics::remove_surface(resized.get_id());
    session.shutdown_and_check();
}

TEST_SUITE_END();
