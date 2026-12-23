// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TestEditorUi.h"

#include "Core/Log.h"
#include "Graphics/Renderer.h"
#include "ImGuiBackend.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"
#include "ShaderCompilation.h"
#include "TestEditorUiPlatform.h"
#include "TestEditorUiWidgets.h"
#include "Theme.h"

#include <imgui.h>

#include <optional>
#include <string>

using namespace primal;

// Dear ImGui on the engine: one window with a surface (no camera, so the scene is the clear color), ImGui's demo in a
// full-window dock space, a small window with the frame time and the backend, and one each for the platform
// services and the editor's widgets.
//   Esc (when ImGui doesn't use the keyboard), or closing the window and saying yes: quit
//   PRIMAL_GRAPHICS=vulkan|d3d12: the backend (the platform's default without it)
//   PRIMAL_TEST_FRAMES=<n>: quit after n frames (scripts)

namespace
{

namespace backend = editor::ui::imgui_backend;

struct State
{
    platform::Window window;
    graphics::Surface surface;
    graphics::GraphicsPlatform platform{};
    bool is_renderer_started{false};
    bool is_ui_started{false};
    u32 frame_limit{0}; // 0: no limit
    u32 frame_count{0};
    f32 theme_scale{0.f}; // the display scale the theme was applied for
};

State state{};

auto selected_platform() -> std::optional<graphics::GraphicsPlatform>
{
    const std::string name{test_env_value("PRIMAL_GRAPHICS")};
    if (name.empty())
    {
#if PRIMAL_PLATFORM_WINDOWS
        return graphics::GraphicsPlatform::direct3d12;
#else
        return graphics::GraphicsPlatform::vulkan;
#endif
    }
    if (name == "vulkan")
    {
        return graphics::GraphicsPlatform::vulkan;
    }
    if (name == "d3d12")
    {
        return graphics::GraphicsPlatform::direct3d12;
    }
    log::error(log::Category::test, "Unknown PRIMAL_GRAPHICS value '{}' (expected vulkan or d3d12)", name);
    return std::nullopt;
}

auto on_window_event(const platform::WindowEvent &event) -> void
{
    using platform::WindowEvent;
    if (state.is_ui_started)
    {
        backend::on_window_event(event);
    }

    switch (event.type)
    {
        case WindowEvent::Type::closed: platform::post_quit(); break;
        case WindowEvent::Type::close_requested: platform_panel::ask_to_close(); break;
        case WindowEvent::Type::resized:
            if (state.surface.is_valid())
            {
                state.surface.resize(state.window.width(), state.window.height());
            }
            break;
        case WindowEvent::Type::key_down:
            if (event.key == input::InputCode::key_escape &&
                !(state.is_ui_started && ImGui::GetIO().WantCaptureKeyboard))
            {
                platform::post_quit();
            }
            break;
        default: break;
    }
}

auto draw_ui() -> void
{
    ImGui::DockSpaceOverViewport(0, nullptr, ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::ShowDemoWindow();

    if (ImGui::Begin("Engine"))
    {
        const ImGuiIO &io{ImGui::GetIO()};
        const char *const name{state.platform == graphics::GraphicsPlatform::vulkan ? "Vulkan" : "Direct3D 12"};
        ImGui::Text("Backend: %s", name);
        ImGui::Text(
            "Frame: %.3f ms (%.0f fps)", static_cast<double>(1000.f / io.Framerate), static_cast<double>(io.Framerate));
        ImGui::Text(
            "Window: %.0f x %.0f", static_cast<double>(io.DisplaySize.x), static_cast<double>(io.DisplaySize.y));
        ImGui::Text("Mouse: %.0f, %.0f", static_cast<double>(io.MousePos.x), static_cast<double>(io.MousePos.y));
    }
    ImGui::End();
    platform_panel::draw(state.window);
    widgets_panel::draw();
}

}

auto EngineTest::initialize() -> bool
{
    const std::optional<graphics::GraphicsPlatform> platform{selected_platform()};
    if (!platform)
    {
        return false;
    }
    state.platform = *platform;
    if (!::compile_shaders(state.platform))
    {
        log::error(log::Category::test, "The engine shaders could not be compiled.");
        return false;
    }
    if (!graphics::initialize(state.platform))
    {
        log::error(log::Category::test, "The renderer could not be initialized.");
        return false;
    }
    state.is_renderer_started = true;

    const platform::WindowInitInfo info{
        .callback = &on_window_event,
        .caption = "Primal editor UI",
        .left = 100,
        .top = 100,
        .width = 1280,
        .height = 720,
        .confirm_close = true};
    state.window = platform::create_window(&info);
    if (!state.window.is_valid())
    {
        return false;
    }
    state.surface = graphics::create_surface(state.window);
    if (!state.surface.is_valid())
    {
        return false;
    }
    state.is_ui_started = backend::initialize({.window = state.window});
    if (!state.is_ui_started)
    {
        return false;
    }
    // Without its fonts the editor still works, with ImGui's.
    static_cast<void>(editor::ui::load_fonts(platform::executable_directory() / "fonts"));
    state.frame_limit = test_env_u32("PRIMAL_TEST_FRAMES", 0);
    return true;
}

auto EngineTest::run(const float dt) -> void
{
    // The window may have moved to a display with another scale.
    if (const f32 scale{state.window.display_scale()}; scale != state.theme_scale)
    {
        editor::ui::apply_theme(scale);
        state.theme_scale = scale;
    }
    backend::new_frame(dt);
    draw_ui();
    const graphics::UiDrawData &ui{backend::render()};
    const graphics::SurfaceFrame frame{.surface = state.surface, .ui = &ui};
    graphics::render_frame({&frame, 1});

    ++state.frame_count;
    if (state.frame_limit != 0 && state.frame_count >= state.frame_limit)
    {
        log::info(log::Category::test, "Quit after {} frames.", state.frame_count);
        platform::post_quit();
    }
}

auto EngineTest::shutdown() -> void
{
    platform_panel::shutdown();
    if (state.is_ui_started)
    {
        state.is_ui_started = false; // removing the window still sends events
        backend::shutdown();
    }
    if (state.surface.is_valid())
    {
        graphics::remove_surface(state.surface.get_id());
        state.surface = {};
    }
    if (state.window.is_valid())
    {
        platform::remove_window(state.window.get_id());
        state.window = {};
    }
    if (state.is_renderer_started)
    {
        graphics::shutdown();
        state.is_renderer_started = false;
    }
}

auto EngineTest::result() const -> int
{
    const graphics::ValidationStats stats{graphics::validation_stats()};
    if (stats.error_count > 0 || stats.warning_count > 0)
    {
        log::error(
            log::Category::test,
            "The renderer's validation reported {} errors and {} warnings.",
            stats.error_count,
            stats.warning_count);
        return 1;
    }
    return 0;
}
