// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TestSession.h"

#include "Common/PlatformDetection.h"
#include "Core/Log.h"
#include "EngineAPI/RenderComponents.h"
#include "GpuTestHelpers.h"
#include "ShaderCompilation.h"
#include "Utilities/Math.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace primal;

namespace graphics_test
{
namespace
{

// NOTE: global, because the window event callback is a plain function.
std::array<View, max_views> views{};

// CI sets PRIMAL_TEST_REQUIRE_VALIDATION=1: a debug build that runs without the validation layer (not installed,
// or turned off) then fails, instead of passing without having checked anything.
auto is_validation_required() -> bool
{
#ifdef _DEBUG
    constexpr const char *name{"PRIMAL_TEST_REQUIRE_VALIDATION"};
#if PRIMAL_PLATFORM_WINDOWS
    // std::getenv is deprecated by MSVC (C4996).
    char *env{nullptr};
    size_t size{0};
    if (_dupenv_s(&env, &size, name) != 0 || !env)
    {
        return false;
    }
    const bool required{env[0] == '1'};
    std::free(env);
    return required;
#else
    const char *const env{std::getenv(name)};
    return env != nullptr && env[0] == '1';
#endif
#else
    // Validation is only on in debug builds.
    return false;
#endif
}

auto find_view(const platform::WindowId id) -> View *
{
    for (View &view : views)
    {
        if (view.window.is_valid() && view.window.get_id() == id)
        {
            return &view;
        }
    }
    return nullptr;
}

auto on_window_event(const platform::WindowEvent &event) -> void
{
    View *const view{find_view(event.window)};
    if (!view)
    {
        return;
    }

    switch (event.type)
    {
        case platform::WindowEvent::Type::resized:
        {
            const u32 width{view->window.width()};
            const u32 height{view->window.height()};
            ++view->resize_count;
            if (view->surface.is_valid())
            {
                view->surface.resize(width, height);
            }
            if (view->camera_entity.is_valid() && height != 0)
            {
                if (render::Camera *const camera{
                        game_entity::world().write<render::Camera>(ecs::entity_id{view->camera_entity.get_id()})})
                {
                    camera->aspect_ratio = static_cast<f32>(width) / static_cast<f32>(height);
                }
            }
        }
        break;
        case platform::WindowEvent::Type::closed: view->is_closed = true; break;
        default: break;
    }
}

auto destroy_view(View &view) -> void
{
    const View temp{view};
    view = {};
    // NOTE: the graphics surface goes first, it presents to the window.
    if (temp.surface.is_valid())
    {
        graphics::remove_surface(temp.surface.get_id());
    }
    if (temp.window.is_valid())
    {
        platform::remove_window(temp.window.get_id());
    }
    if (temp.camera_entity.is_valid())
    {
        game_entity::remove(temp.camera_entity.get_id());
    }
}

auto default_platform() -> graphics::GraphicsPlatform
{
#if PRIMAL_PLATFORM_WINDOWS
    return graphics::GraphicsPlatform::direct3d12;
#else
    return graphics::GraphicsPlatform::vulkan;
#endif
}

}

auto pump_events() -> void
{
    REQUIRE(platform::pump_events());
}

auto pump_events_until(const std::function<bool()> &done, std::chrono::milliseconds timeout) -> bool
{
    const auto deadline{std::chrono::steady_clock::now() + timeout};
    while (true)
    {
        pump_events();
        if (done())
        {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
    }
}

auto platform() -> graphics::GraphicsPlatform
{
    constexpr const char *name{"PRIMAL_GRAPHICS"};
    // The value is copied: the environment's memory is freed right after it is read.
    std::string value;
#if PRIMAL_PLATFORM_WINDOWS
    // std::getenv is deprecated by MSVC (C4996).
    char *env{nullptr};
    size_t size{0};
    if (_dupenv_s(&env, &size, name) == 0 && env)
    {
        value = env;
        std::free(env);
    }
#else
    const char *const env{std::getenv(name)};
    if (env)
    {
        value = env;
    }
#endif
    if (value.empty())
    {
        return default_platform();
    }
    if (value == "vulkan")
    {
        return graphics::GraphicsPlatform::vulkan;
    }
    if (value == "d3d12")
    {
        return graphics::GraphicsPlatform::direct3d12;
    }
    log::error(log::Category::test, "Unknown PRIMAL_GRAPHICS value '{}' (expected vulkan or d3d12)", value);
    return graphics::GraphicsPlatform::count;
}

auto create_entity(math::v3 position, math::v3 rotation) -> game_entity::Entity
{
    transform::InitInfo transform_info{};
    const math::v4 rotation_quaternion{math::quat_from_euler(rotation)};
    transform_info.position[0] = position.x;
    transform_info.position[1] = position.y;
    transform_info.position[2] = position.z;
    transform_info.rotation[0] = rotation_quaternion.x;
    transform_info.rotation[1] = rotation_quaternion.y;
    transform_info.rotation[2] = rotation_quaternion.z;
    transform_info.rotation[3] = rotation_quaternion.w;

    const game_entity::EntityInfo entity_info{.transform = &transform_info};
    const game_entity::Entity entity{game_entity::create(entity_info)};
    REQUIRE_MESSAGE(entity.is_valid(), "the entity could not be created");
    return entity;
}

Session::Session()
{
    const graphics::GraphicsPlatform backend{platform()};
    REQUIRE_MESSAGE(backend != graphics::GraphicsPlatform::count, "PRIMAL_GRAPHICS must be vulkan or d3d12");
    if (!::compile_shaders(backend))
    {
        static_cast<void>(gpu_unavailable("the engine shaders could not be compiled (see the log above)"));
        _skipped = true;
        return;
    }
    if (!graphics::initialize(backend))
    {
        static_cast<void>(gpu_unavailable(
            "the renderer didn't start (Vulkan needs a 1.3 device, D3D12 a 12_0 device or WARP; the log above says "
            "what is missing)"));
        _skipped = true;
        return;
    }
    _renderer_started = true;

    const bool vsync{false};
    graphics::set_option(graphics::RendererOption::vsync, &vsync, sizeof(vsync));
}

Session::~Session()
{
    shutdown();
}

auto Session::is_running() const -> bool
{
    return _renderer_started && !_skipped;
}

auto Session::add_view(const char *caption, s32 width, s32 height, bool with_camera) -> View &
{
    const auto free_view{
        std::ranges::find_if(views, [](const View &candidate) { return !candidate.window.is_valid(); })};
    REQUIRE_MESSAGE(free_view != views.end(), "all views are in use");
    View &view{*free_view};

    const platform::WindowInitInfo info{
        .callback = &on_window_event,
        .parent = nullptr,
        .caption = caption,
        .left = 50,
        .top = 50,
        .width = width,
        .height = height};
    view.window = platform::create_window(&info);
    if (!view.window.is_valid())
    {
        static_cast<void>(gpu_unavailable("no window: the tests need a display (X11 or Wayland; Xvfb will do)"));
        _skipped = true;
        return view;
    }
    view.surface = graphics::create_surface(view.window);
    if (!view.surface.is_valid())
    {
        static_cast<void>(gpu_unavailable("the graphics surface of the window could not be made"));
        platform::remove_window(view.window.get_id());
        view = {};
        _skipped = true;
        return view;
    }

    if (with_camera)
    {
        view.camera_entity = create_entity({.x = 0.f, .y = 3.f, .z = -10.f}, {.x = 0.25f, .y = 0.f, .z = 0.f});
        const u32 window_height{view.window.height()};
        const f32 aspect_ratio{
            window_height != 0 ? static_cast<f32>(view.window.width()) / static_cast<f32>(window_height) : 1.f};
        game_entity::world().add(
            ecs::entity_id{view.camera_entity.get_id()}, render::Camera{.aspect_ratio = aspect_ratio});
    }
    return view;
}

auto Session::remove_view(View &view) -> void
{
    destroy_view(view);
}

auto Session::view(u32 index) -> View &
{
    REQUIRE(index < max_views);
    return views[index];
}

auto Session::render_empty_frames(u32 count) const -> void
{
    if (_skipped || !_renderer_started)
    {
        return;
    }
    for (u32 i{0}; i < count; ++i)
    {
        pump_events();
        std::vector<graphics::SurfaceFrame> frames;
        for (const View &view : views)
        {
            if (view.is_valid())
            {
                frames.push_back({.surface = view.surface});
            }
        }
        graphics::render_frame(frames);
    }
}

auto Session::shutdown() -> void
{
    if (!_renderer_started)
    {
        return;
    }
    _renderer_started = false;
    for (View &view : views)
    {
        destroy_view(view);
    }
    graphics::shutdown();
}

auto Session::shutdown_and_check() -> void
{
    if (!_renderer_started)
    {
        return;
    }
    shutdown();
    if (_skipped)
    {
        return;
    }

    // After shutdown(): destroying the device is when the layer reports what was leaked.
    const graphics::ValidationStats stats{graphics::validation_stats()};
    CHECK_MESSAGE(
        stats.error_count == 0, "validation errors were reported: " << stats.error_count << " (see the log above)");
    CHECK_MESSAGE(
        stats.warning_count == 0,
        "validation warnings were reported: " << stats.warning_count << " (see the log above)");
    if (is_validation_required())
    {
        CHECK_MESSAGE(
            stats.is_enabled, "PRIMAL_TEST_REQUIRE_VALIDATION=1, but validation (layer or debug layer) wasn't active");
    }
}

}
