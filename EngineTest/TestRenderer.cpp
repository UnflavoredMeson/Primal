// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TestRenderer.h"

#include "Components/Script.h"
#include "Content/ContentToEngine.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"
#include "Graphics/FrameTimings.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Input/Input.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"
#include "RendererActors.h"
#include "Scripts.h"
#include "ShaderHotReload.h"
#include "Utilities/Math.h"
#include "Utilities/Utilities.h"

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#if TEST_RENDERER

using namespace primal;

// Multithreading test worker spawn code ////////////////////////////////////////////
#define ENABLE_TEST_WORKERS 0

constexpr u32 num_threads{8};
bool shutdown{false};
std::thread workers[num_threads];

utl::vector<u8> buffer(1024 * 1024, 0);
// Test worker for upload context
auto buffer_test_worker() -> void
{
    while (!shutdown)
    {
        // auto* resource = graphics::d3d12::d3dx::create_buffer(buffer.data(), static_cast<u32>(buffer.size()));
        //  NOTE: We can also use core::release(resource) since we're not using the buffer for rendering.
        //        However, this is a nice test for deferred_release functionality.
        // graphics::d3d12::core::deferred_release(resource);
    }
}

template <class FnPtr, class... Args>
auto init_test_workers([[maybe_unused]] FnPtr &&fnPtr, [[maybe_unused]] Args &&...args) -> void
{
#if ENABLE_TEST_WORKERS
    shutdown = false;
    for (auto &w : workers)
    {
        w = std::thread(std::forward<FnPtr>(fnPtr), std::forward<Args>(args)...);
    }
#endif
}

auto joint_test_workers() -> void
{
#if ENABLE_TEST_WORKERS
    shutdown = true;
    for (auto &w : workers)
    {
        w.join();
    }
#endif
}

/////////////////////////////////////////////////////////////////////////////////////

using camera_actor = engine_test::SinglePartActor<actor::CameraPart>;

struct CameraSurface
{
    actor::ActorRef<camera_actor> camera;
    graphics::RenderSurface surface{};
};

CameraSurface _surfaces[4]{};

bool is_restarting{false};
bool is_graphics_initialized{false};

auto destroy_camera_surface(CameraSurface &surface) -> void;

auto test_initialize() -> bool;

auto test_shutdown() -> void;

auto create_render_items() -> bool;

auto destroy_render_items() -> void;

auto get_shader_pack_groups() -> std::span<const content::ShaderPackGroup>;

auto generate_lights() -> void;

auto remove_lights() -> void;

auto test_lights(const f32) -> void;

auto window_event_handler(const platform::WindowEvent &event) -> void
{
    for (CameraSurface &surface : _surfaces)
    {
        const platform::Window window{surface.surface.window};
        if (!window.is_valid() || window.get_id() != event.window)
        {
            continue;
        }

        switch (event.type)
        {
            case platform::WindowEvent::Type::closed:
            {
                destroy_camera_surface(surface);
                bool all_closed{true};
                for (const CameraSurface &other : _surfaces)
                {
                    if (other.surface.window.is_valid() && !other.surface.window.is_closed())
                    {
                        all_closed = false;
                        break;
                    }
                }
                if (all_closed && !is_restarting)
                {
                    platform::post_quit();
                }
                return;
            }
            case platform::WindowEvent::Type::resized:
            {
                const u32 width{window.width()};
                const u32 height{window.height()};
                if (width && height && surface.surface.surface.is_valid())
                {
                    surface.surface.surface.resize(width, height);
                    if (const camera_actor *const camera{surface.camera.get()})
                    {
                        camera->part().set_aspect_ratio(static_cast<f32>(width) / static_cast<f32>(height));
                    }
                }
                return;
            }
            case platform::WindowEvent::Type::key_down:
            {
                if (event.key == input::InputCode::key_return && (event.modifiers & input::ModifierKey::alt))
                {
                    window.set_fullscreen(!window.is_fullscreen());
                }
                else if (event.key == input::InputCode::key_escape)
                {
                    window.close();
                }
                else if (event.key == input::InputCode::key_space)
                {
                    bool vsync{false};
                    graphics::get_option(graphics::RendererOption::vsync, &vsync, sizeof(bool));
                    vsync = !vsync;
                    graphics::set_option(graphics::RendererOption::vsync, &vsync, sizeof(bool));
                }
                else if (event.key == input::InputCode::key_f11)
                {
                    is_restarting = true;
                    test_shutdown();
                    test_initialize();
                }
                return;
            }
            default: return;
        }
    }
}

auto read_file(const std::filesystem::path &path, std::unique_ptr<u8[]> &data, u64 &size) -> bool
{
    if (!std::filesystem::exists(path))
    {
        return false;
    }

    size = std::filesystem::file_size(path);
    assert(size);
    if (!size)
    {
        return false;
    }
    data = std::make_unique<u8[]>(size);
    std::ifstream file{path, std::ios::in | std::ios::binary};
    if (!file || !file.read(reinterpret_cast<char *>(data.get()), size))
    {
        file.close();
        return false;
    }

    file.close();
    return true;
}

auto create_camera_surface(CameraSurface &surface) -> void
{
    surface.surface.surface = graphics::create_surface(surface.surface.window);
    surface.camera = actor::spawn<camera_actor>(
        engine_test::spawn_info("Camera", {.x = 13.76f, .y = 3.f, .z = -1.1f}, {.x = -0.137f, .y = -1.70f, .z = 0.f}),
        render::Camera{
            .projection = render::Projection::perspective,
            .up = {.x = 0.f, .y = 1.f, .z = 0.f},
            .field_of_view = 0.25f,
            .aspect_ratio =
                static_cast<f32>(surface.surface.window.width()) / static_cast<f32>(surface.surface.window.height()),
            .near_z = 0.1f,
            .far_z = 100.f});
    actor::Actor *const camera{surface.camera.get()};
    assert(camera != nullptr);
    engine_test::add_camera_controller(*camera);
}

auto destroy_camera_surface(CameraSurface &surface) -> void
{
    const CameraSurface temp{surface};
    surface = {};

    if (temp.surface.surface.is_valid())
    {
        graphics::remove_surface(temp.surface.surface.get_id());
    }
    if (temp.surface.window.is_valid())
    {
        platform::remove_window(temp.surface.window.get_id());
    }
    actor::destroy(temp.camera.id());
}

auto test_initialize() -> bool
{
    const platform::WindowInitInfo info[]{
        {.callback = &window_event_handler,
         .caption = "Render window 1",
         .left = 100 - 3000,
         .top = 100 - 700,
         .width = 400,
         .height = 800},
        {.callback = &window_event_handler,
         .caption = "Render window 2",
         .left = 150 - 3000,
         .top = 150 - 700,
         .width = 800,
         .height = 400},
        {.callback = &window_event_handler,
         .caption = "Render window 3",
         .left = 200 - 3000,
         .top = 200 - 700,
         .width = 400,
         .height = 400},
        {.callback = &window_event_handler,
         .caption = "Render window 4",
         .left = 250 - 3000,
         .top = 250 - 700,
         .width = 800,
         .height = 600},
    };
    static_assert(std::size(info) == std::size(_surfaces));

    for (u32 i{0}; i < std::size(_surfaces); ++i)
    {
        CameraSurface &surface{_surfaces[i]};
        surface.surface.window = platform::create_window(&info[i]);
        if (!surface.surface.window.is_valid())
        {
            for (u32 j{0}; j <= i; ++j)
            {
                platform::Window &window{_surfaces[j].surface.window};
                if (window.is_valid())
                {
                    platform::remove_window(window.get_id());
                    window = {};
                }
            }
            return false;
        }
    }

    if (!graphics::initialize(test_graphics_platform))
    {
        log::error(
            log::Category::test,
            "Graphics initialization failed. Build ShaderCompilerTool first if the engine shaders are missing.");
        for (CameraSurface &surface : _surfaces)
        {
            if (surface.surface.window.is_valid())
            {
                platform::remove_window(surface.surface.window.get_id());
                surface.surface.window = {};
            }
        }
        return false;
    }
    is_graphics_initialized = true;
    // The vsync is on unless PRIMAL_TEST_VSYNC=0: a measurement wants the frame time, not the display's pace. The
    // swapchains are made after this, so they get the present mode.
    bool vsync{test_env_bool("PRIMAL_TEST_VSYNC", true)};
    graphics::set_option(graphics::RendererOption::vsync, &vsync, sizeof(vsync));
    shader_hot_reload::watch_engine_shaders(test_graphics_platform);

    for (CameraSurface &surface : _surfaces)
    {
        create_camera_surface(surface);
    }

    init_test_workers(buffer_test_worker);

    generate_lights();

    if (!create_render_items())
    {
        return false;
    }
    shader_hot_reload::watch_shader_pack(
        "../../EngineTest/TestShader.shaders", get_shader_pack_groups(), test_graphics_platform);

    input::InputSource source{};
    source.binding = std::hash<std::string>()("move");
    source.source_type = input::InputSource::keyboard;
    source.code = input::InputCode::key_a;
    source.multiplier = 1.f;
    source.axis = input::Axis::x;
    input::bind(source);

    source.code = input::InputCode::key_d;
    source.multiplier = -1.f;
    input::bind(source);

    source.code = input::InputCode::key_w;
    source.multiplier = 1.f;
    source.axis = input::Axis::z;
    input::bind(source);

    source.code = input::InputCode::key_s;
    source.multiplier = -1.f;
    input::bind(source);

    source.code = input::InputCode::key_q;
    source.multiplier = -1.f;
    source.axis = input::Axis::y;
    input::bind(source);

    source.code = input::InputCode::key_e;
    source.multiplier = 1.f;
    input::bind(source);

    is_restarting = false;
    return true;
}

auto test_shutdown() -> void
{
    shader_hot_reload::stop();
    if (!is_graphics_initialized)
    {
        return;
    }
    is_graphics_initialized = false;
    actor::destroy_all();
    script::end_game_scripts();

    input::unbind(std::hash<std::string>()("move"));
    destroy_render_items();
    remove_lights();
    joint_test_workers();

    for (u32 i{0}; i < std::size(_surfaces); ++i)
    {
        destroy_camera_surface(_surfaces[i]);
    }

    graphics::shutdown();
}

auto EngineTest::initialize() -> bool
{
    return test_initialize();
}

auto EngineTest::run(const f32 dt) -> void
{
    [[maybe_unused]] static u32 counter{0};
    static const u32 light_set_key{0};
    ++counter;
    // if ((counter % 90) == 0) light_set_key = (light_set_key + 1) % 2;

    // The frame limit: PRIMAL_TEST_FRAMES=n ends the run after n frames, so a measurement ends by itself.
    static const u32 frame_limit{test_env_u32("PRIMAL_TEST_FRAMES", 0)};
    if (frame_limit && counter >= frame_limit)
    {
        platform::post_quit();
        return;
    }

    static_cast<void>(shader_hot_reload::update());
    // test_lights(dt);
    graphics::scene::prepare();

    // The frame's phases: the averages since the last print.
    static u32 timing_counter{0};
    if ((++timing_counter % 100) == 0)
    {
        const graphics::FrameTimings timings{graphics::frame_timings()};
        log::info(
            log::Category::test,
            "Frame phases (ms): scene {:.3f}, collect {:.3f}, jobs {:.3f}, record {:.3f}, submit {:.3f}, total {:.3f}, "
            "{} items",
            timings.scene_prepare_ms,
            timings.collect_ms,
            timings.jobs_ms,
            timings.record_ms,
            timings.submit_ms,
            timings.total_ms,
            timings.render_items);
    }

    // One frame with every surface in it.
    std::array<graphics::SurfaceFrame, std::size(_surfaces)> frames{};
    u32 frame_count{0};
    for (u32 i{0}; i < std::size(_surfaces); ++i)
    {
        const camera_actor *const camera{_surfaces[i].camera.get()};
        if (!_surfaces[i].surface.surface.is_valid() || camera == nullptr)
        {
            continue;
        }
        graphics::SurfaceFrame &frame{frames[frame_count++]};
        frame.surface = _surfaces[i].surface.surface;
        frame.info.light_set_key = light_set_key;
        frame.info.average_frame_time = dt;
        frame.info.camera_entity = camera->part().entity().get_id();
    }
    graphics::render_frame(std::span<const graphics::SurfaceFrame>{frames.data(), frame_count});
}

auto EngineTest::shutdown() -> void
{
    test_shutdown();
}

#endif
