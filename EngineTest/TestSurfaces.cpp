// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TestSurfaces.h"

#include "Core/Log.h"
#include "Graphics/Renderer.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"

#include <array>
#include <span>

using namespace primal;

namespace
{

constexpr std::size_t surface_count{4};

struct TestSurface
{
    platform::Window window{};
    graphics::Surface surface{};
};

std::array<TestSurface, surface_count> surfaces{};
bool vsync{true};

auto window_event_handler(const primal::platform::WindowEvent &event) -> void
{
    if (event.type == primal::platform::WindowEvent::Type::closed)
    {
        bool all_closed{true};
        for (const auto &surface : surfaces)
        {
            if (surface.window.is_valid() && !surface.window.is_closed())
            {
                all_closed = false;
                break;
            }
        }
        if (all_closed)
        {
            primal::platform::post_quit();
        }
        return;
    }

    if (event.type != primal::platform::WindowEvent::Type::key_down)
    {
        return;
    }

    switch (event.key)
    {
        case primal::input::InputCode::key_escape: primal::platform::post_quit(); break;
        case primal::input::InputCode::key_space:
        {
            // The vsync is the swapchain's present mode: the swapchain is recreated when it changes.
            vsync = !vsync;
            primal::graphics::set_option(primal::graphics::RendererOption::vsync, &vsync, sizeof(vsync));
            primal::log::info(primal::log::Category::test, "Vsync: {}", vsync);
        }
        break;
        default: break;
    }
}

auto create_surfaces() -> bool
{
    constexpr primal::platform::WindowInitInfo info[]{
        {.callback = &window_event_handler,
         .caption = "Surface window 1",
         .left = 100,
         .top = 100,
         .width = 400,
         .height = 800},
        {.callback = &window_event_handler,
         .caption = "Surface window 2",
         .left = 520,
         .top = 100,
         .width = 800,
         .height = 400},
        {.callback = &window_event_handler,
         .caption = "Surface window 3",
         .left = 100,
         .top = 920,
         .width = 400,
         .height = 400},
        {.callback = &window_event_handler,
         .caption = "Surface window 4",
         .left = 520,
         .top = 520,
         .width = 800,
         .height = 600},
    };
    static_assert(std::size(info) == surface_count);

    for (std::size_t index{0}; index < surfaces.size(); ++index)
    {
        TestSurface &surface{surfaces[index]};
        surface.window = primal::platform::create_window(&info[index]);
        if (!surface.window.is_valid())
        {
            return false;
        }
        surface.surface = primal::graphics::create_surface(surface.window);
        if (!surface.surface.is_valid())
        {
            return false;
        }
    }
    return true;
}

auto remove_surfaces() -> void
{
    for (TestSurface &surface : surfaces)
    {
        if (surface.surface.is_valid())
        {
            primal::graphics::remove_surface(surface.surface.get_id());
            surface.surface = {};
        }
        if (surface.window.is_valid())
        {
            primal::platform::remove_window(surface.window.get_id());
            surface.window = {};
        }
    }
}

}

auto EngineTest::initialize() -> bool
{
    if (!primal::graphics::initialize(primal::graphics::GraphicsPlatform::vulkan))
    {
        primal::log::error(primal::log::Category::test, "The Vulkan backend could not be initialized.");
        return false;
    }

    if (!create_surfaces())
    {
        primal::log::error(primal::log::Category::test, "The surfaces could not be created.");
        remove_surfaces();
        primal::graphics::shutdown();
        return false;
    }
    return true;
}

auto EngineTest::run([[maybe_unused]] const float dt) -> void
{
    // One frame with every surface in it.
    std::array<primal::graphics::SurfaceFrame, surface_count> frames{};
    u32 frame_count{0};
    for (const TestSurface &surface : surfaces)
    {
        if (!surface.surface.is_valid())
        {
            continue;
        }
        frames[frame_count].surface = surface.surface;
        ++frame_count;
    }
    primal::graphics::render_frame(std::span<const primal::graphics::SurfaceFrame>{frames.data(), frame_count});
}

auto EngineTest::shutdown() -> void
{
    remove_surfaces();
    primal::graphics::shutdown();
}

auto EngineTest::result() const -> int
{
    const auto stats{primal::graphics::validation_stats()};
    if (stats.error_count > 0 || stats.warning_count > 0)
    {
        primal::log::error(
            primal::log::Category::test,
            "The Vulkan backend reported {} errors and {} warnings.",
            stats.error_count,
            stats.warning_count);
        return 1;
    }
    return 0;
}
