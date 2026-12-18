// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Graphics/Renderer.h"
#include "TestSession.h"

#include <doctest.h>

using namespace primal;

// Surfaces without a camera or render items: each frame is the gpass clear color shown through post-processing.
// A test passes when nothing crashes or asserts and the validation layer reports nothing. Sizes are compared with
// the window they belong to, never with the numbers the test asked for: a window manager may change them.

namespace
{

constexpr u32 frame_count{10};

auto add_views(graphics_test::Session &session) -> bool
{
    session.add_view("Surface 1", 200, 400, false);
    session.add_view("Surface 2", 400, 200, false);
    session.add_view("Surface 3", 200, 200, false);
    session.add_view("Surface 4", 400, 300, false);
    return session.is_running();
}

}

TEST_SUITE_BEGIN("graphics surface");

TEST_CASE("the renderer starts and stops without a surface")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    session.shutdown_and_check();
}

TEST_CASE("surfaces render and have the size of their windows")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    if (!add_views(session))
    {
        return;
    }

    session.render_empty_frames(frame_count);

    for (u32 i{0}; i < graphics_test::max_views; ++i)
    {
        CAPTURE(i);
        const graphics_test::View &view{session.view(i)};
        REQUIRE(view.is_valid());
        CHECK_MESSAGE(view.surface.width() == view.window.width(), "the surface should be as wide as its window");
        CHECK_MESSAGE(view.surface.height() == view.window.height(), "the surface should be as tall as its window");
    }

    session.shutdown_and_check();
}

TEST_CASE("a surface follows its window when the window is resized")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    if (!add_views(session))
    {
        return;
    }
    session.render_empty_frames(frame_count);

    graphics_test::View &view{session.view(1)};
    const u32 width_before{view.surface.width()};
    const u32 height_before{view.surface.height()};

    SUBCASE("larger")
    {
        view.resize_count = 0;
        view.window.resize(640, 480);
        const bool resized{graphics_test::pump_events_until([&] { return view.resize_count > 0; })};
        session.render_empty_frames(frame_count);

        CHECK_MESSAGE(resized, "the window should send a resized event");
        CHECK_MESSAGE(view.surface.width() > width_before, "the surface should have grown wider");
        CHECK_MESSAGE(view.surface.height() > height_before, "the surface should have grown taller");
    }

    SUBCASE("smaller")
    {
        view.resize_count = 0;
        view.window.resize(160, 120);
        const bool resized{graphics_test::pump_events_until([&] { return view.resize_count > 0; })};
        session.render_empty_frames(frame_count);

        CHECK_MESSAGE(resized, "the window should send a resized event");
        CHECK_MESSAGE(view.surface.width() < width_before, "the surface should have shrunk narrower");
        CHECK_MESSAGE(view.surface.height() < height_before, "the surface should have shrunk shorter");
    }

    CHECK(view.surface.width() == view.window.width());
    CHECK(view.surface.height() == view.window.height());
    session.shutdown_and_check();
}

TEST_CASE("surfaces are removed and created while the others keep rendering")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    if (!add_views(session))
    {
        return;
    }
    session.render_empty_frames(frame_count);

    session.remove_view(session.view(0));
    session.remove_view(session.view(2));
    session.render_empty_frames(frame_count);
    CHECK_FALSE(session.view(0).is_valid());
    CHECK(session.view(1).is_valid());

    // The free slots are used again.
    const graphics_test::View &added{session.add_view("Surface 5", 320, 240, false)};
    CHECK(&added == &session.view(0));
    session.render_empty_frames(frame_count);

    session.shutdown_and_check();
}

TEST_CASE("the renderer is restarted in the same process and renders again")
{
    for (u32 round{0}; round < 3; ++round)
    {
        CAPTURE(round);
        graphics_test::Session session{};
        if (!session.is_running())
        {
            return;
        }
        if (!add_views(session))
        {
            return;
        }
        session.render_empty_frames(frame_count);
        session.shutdown_and_check();
    }
}

TEST_SUITE_END();
