// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorApp.h"

#include "Common/PlatformDetection.h"
#include "Common/PrimitiveTypes.h"
#include "Components/Entity.h"
#include "Components/Transform.h"
#include "Core/Log.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "ImGuiBackend.h"
#include "Layout.h"
#include "Model/EditorContent.h"
#include "Model/EditorSettings.h"
#include "Model/EditorState.h"
#include "Model/Import.h"
#include "Model/PathText.h"
#include "Model/PrefabEditing.h"
#include "Model/ProjectActions.h"
#include "Model/SceneMeshes.h"
#include "Model/SceneView.h"
#include "Model/ViewLayout.h"
#include "Model/ViewportPicking.h"
#include "Model/ViewportState.h"
#include "Panels/EditorUi.h"
#include "Panels/Registry.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"
#include "ShaderCompilation.h"
#include "ShaderHotReload.h"
#include "Theme.h"

#include <array>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

import primal.jobs;

namespace primal::editor::app
{
namespace
{

struct App
{
    platform::Window window;
    graphics::Surface surface;
    std::array<game_entity::Entity, model::view_count> cameras; // the renderer's, one for each view
    model::EditorState state;
    model::EditorContent content;
    model::SceneMeshes meshes;
    model::SceneView scene_view;
    std::filesystem::path settings_file;
    std::string caption;  // the window's
    f32 theme_scale{0.f}; // the display scale the theme was applied for
    bool is_renderer_started{false};
    bool is_ui_started{false};
    bool are_panels_registered{false};
};

// Set while run() runs: the window's callback has no user data.
App *running_app{nullptr};

auto environment_value(const char *const name) -> std::string
{
#ifdef _MSC_VER
    // std::getenv is deprecated by MSVC (C4996).
    char *value{nullptr};
    size_t size{0};
    if (_dupenv_s(&value, &size, name) != 0 || !value)
    {
        return {};
    }
    std::string text{value};
    std::free(value);
    return text;
#else
    const char *const value{std::getenv(name)};
    return value ? std::string{value} : std::string{};
#endif
}

auto frame_limit() -> u32 // 0: no limit
{
    const std::string text{environment_value("PRIMAL_EDITOR_FRAMES")};
    u32 frames{0};
    std::from_chars(text.data(), text.data() + text.size(), frames);
    return frames;
}

auto selected_backend() -> std::optional<graphics::GraphicsPlatform>
{
    const std::string name{environment_value("PRIMAL_GRAPHICS")};
    if (name.empty())
    {
        return default_shader_platform;
    }
    if (name == "vulkan")
    {
        return graphics::GraphicsPlatform::vulkan;
    }
    if (name == "d3d12")
    {
        return graphics::GraphicsPlatform::direct3d12;
    }
    log::error(log::Category::editor, "Unknown PRIMAL_GRAPHICS value '{}' (expected vulkan or d3d12)", name);
    return std::nullopt;
}

auto on_window_event(const platform::WindowEvent &event) -> void
{
    using platform::WindowEvent;
    if (!running_app)
    {
        return;
    }
    if (running_app->is_ui_started)
    {
        ui::imgui_backend::on_window_event(event);
    }
    if (event.type == WindowEvent::Type::closed)
    {
        platform::post_quit();
    }
    else if (event.type == WindowEvent::Type::close_requested)
    {
        model::request(running_app->state, {.type = model::ProjectAction::Type::exit});
    }
    else if (event.type == WindowEvent::Type::resized && running_app->surface.is_valid())
    {
        running_app->surface.resize(running_app->window.width(), running_app->window.height());
    }
}

// The dock layout, and what else the editor remembers.
auto load_user_settings(App &app) -> void
{
    const std::string other_folder{environment_value("PRIMAL_EDITOR_SETTINGS")};
    const std::filesystem::path folder{
        other_folder.empty() ? model::editor_settings_folder() : model::path_from_utf8(other_folder)};
    std::error_code error{};
    std::filesystem::create_directories(folder, error);

    const std::filesystem::path layout_file{folder / "layout.ini"};
    app.state.is_layout_reset_wanted = !std::filesystem::exists(layout_file, error); // the first start
    ui::set_layout_file(layout_file);

    app.state.recent_projects_file = folder / "recent.json";
    if (!std::filesystem::exists(app.state.recent_projects_file, error))
    {
        app.state.browser.tab = model::BrowserTab::new_project; // nothing to open yet
    }
    app.settings_file = folder / "settings.json";
    const model::EditorSettings settings{model::load_settings(app.settings_file)};
    model::restore_layout(app.state.viewport, settings.layout);
    model::set_fly_speed(app.state.viewport, settings.fly_speed);
    if (!app.state.is_layout_reset_wanted)
    {
        panels::close_panels(settings.closed_panels);
    }
}

auto start(App &app) -> bool
{
    const std::optional<graphics::GraphicsPlatform> backend{selected_backend()};
    if (!backend)
    {
        return false;
    }
    if (!::compile_shaders(*backend))
    {
        log::error(log::Category::editor, "The engine's shaders couldn't be compiled.");
        return false;
    }
    if (!graphics::initialize(*backend))
    {
        log::error(log::Category::editor, "The renderer couldn't be started.");
        return false;
    }
    app.is_renderer_started = true;

    const platform::WindowInitInfo info{
        .callback = &on_window_event,
        .caption = "Primal Editor",
        .left = 100,
        .top = 100,
        .width = 1600,
        .height = 900,
        .confirm_close = true};
    app.window = platform::create_window(&info);
    if (!app.window.is_valid())
    {
        return false;
    }
    app.surface = graphics::create_surface(app.window);
    if (!app.surface.is_valid())
    {
        return false;
    }
    for (game_entity::Entity &camera : app.cameras)
    {
        transform::InitInfo transform_info{};
        camera = game_entity::create({.transform = &transform_info});
        if (!camera.is_valid())
        {
            return false;
        }
        game_entity::world().add(ecs::entity_id{camera.get_id()}, render::Camera{});
    }

    // Without it the editor still works, and meshes aren't drawn. It is logged.
    static_cast<void>(
        app.content.load(platform::executable_directory() / "shaders/EditorDefault.shaderpack", *backend).has_value());

    app.is_ui_started = ui::imgui_backend::initialize({.window = app.window});
    if (!app.is_ui_started)
    {
        return false;
    }
    // Without its fonts the editor still works, with ImGui's.
    static_cast<void>(ui::load_fonts(platform::executable_directory() / "fonts"));
    panels::register_editor_panels();
    app.are_panels_registered = true;
    load_user_settings(app);
    app.state.window = app.window;
    app.state.templates_folder = platform::executable_directory() / "ProjectTemplates";
    if (const std::string project{environment_value("PRIMAL_EDITOR_PROJECT")}; !project.empty())
    {
        model::request(app.state, {.type = model::ProjectAction::Type::open, .file = model::path_from_utf8(project)});
    }
    shader_hot_reload::watch_engine_shaders(*backend);
    return true;
}

auto stop(App &app) -> void
{
    shader_hot_reload::stop();
    if (!app.state.import.jobs.empty())
    {
        log::info(log::Category::editor, "Waiting for the end of the running imports.");
    }
    model::shutdown_import(app.state);
    if (app.are_panels_registered)
    {
        model::save_settings(
            app.settings_file,
            {.closed_panels = panels::closed_panels(),
             .fly_speed = model::active_camera(app.state.viewport).fly_speed,
             .layout = app.state.viewport.layout});
        panels::clear_registry();
    }
    if (app.is_ui_started)
    {
        app.is_ui_started = false; // removing the window still sends events
        ui::imgui_backend::shutdown();
    }
    app.scene_view.clear();
    if (app.is_renderer_started)
    {
        app.meshes.clear(app.state);
        graphics::scene::prepare(); // lets go of the content
        app.meshes.destroy_unused();
        app.content.unload();
    }
    for (const game_entity::Entity camera : app.cameras)
    {
        if (camera.is_valid())
        {
            game_entity::remove(camera.get_id());
        }
    }
    const auto remove_surface{[](const graphics::Surface surface)
                              {
                                  if (surface.is_valid())
                                  {
                                      graphics::remove_surface(surface.get_id());
                                  }
                              }};
    for (const model::ViewState &view : app.state.viewport.views)
    {
        remove_surface(view.surface);
    }
    remove_surface(app.surface);
    if (app.window.is_valid())
    {
        platform::remove_window(app.window.get_id());
    }
    if (app.is_renderer_started)
    {
        graphics::shutdown();
    }
}

// The view's surface at the size of its part of the panel.
auto update_view_surface(model::ViewState &view) -> void
{
    const math::u32v2 size{view.wanted_size};
    if (!view.surface.is_valid())
    {
        view.surface = graphics::create_offscreen_surface(size.x, size.y);
    }
    else if (view.surface.width() != size.x || view.surface.height() != size.y)
    {
        view.surface.resize(size.x, size.y);
    }
}

// The renderer's camera follows the view's.
auto update_camera_entity(const game_entity::Entity entity, const model::ViewState &view) -> void
{
    const model::EditorCamera &camera{view.camera};
    entity.set_position(camera.position());
    entity.set_rotation(camera.orientation);
    if (render::Camera *const component{game_entity::world().write<render::Camera>(ecs::entity_id{entity.get_id()})})
    {
        component->aspect_ratio = model::aspect_ratio_of(view);
        component->projection =
            model::is_orthographic(camera.kind) ? render::Projection::orthographic : render::Projection::perspective;
        component->view_width = camera.view_width;
        component->view_height = camera.view_width / component->aspect_ratio;
        component->field_of_view = camera.field_of_view;
        component->near_z = camera.near_z;
        component->far_z = camera.far_z;
    }
}

// Asks the renderer what was clicked. The answer comes some frames later.
auto request_pick(App &app) -> void
{
    const std::optional<model::ViewPick> pick{std::exchange(app.state.viewport.pick, std::nullopt)};
    if (!pick)
    {
        return;
    }
    const graphics::Surface surface{app.state.viewport.views.at(pick->view).surface};
    if (surface.is_valid())
    {
        // The renderer drops its picks before the app is gone. It has the surface, so there is an answer.
        static_cast<void>(graphics::request_pick(
            surface.get_id(),
            static_cast<u32>(pick->position.x),
            static_cast<u32>(pick->position.y),
            [&app, clicked = *pick](const id::id_type entity)
            { model::answer_pick(app.state, app.scene_view, clicked, entity); }));
    }
}

auto run_frame(App &app, const f32 seconds) -> void
{
    // The window may have moved to a display with another scale.
    if (const f32 scale{app.window.display_scale()}; scale != app.theme_scale)
    {
        ui::apply_theme(scale);
        app.theme_scale = scale;
    }
    static_cast<void>(shader_hot_reload::update());

    ui::imgui_backend::new_frame(seconds);
    panels::draw_editor_ui(app.state);

    if (std::string caption{model::window_caption(app.state)}; caption != app.caption)
    {
        app.window.set_caption(caption.c_str());
        app.caption = std::move(caption);
    }

    // The views before the window, whose UI shows their pictures.
    std::array<graphics::SurfaceFrame, model::view_count + 1> frames{};
    size_t count{0};
    std::vector<id::id_type> outlined;
    model::ViewportState &viewport{app.state.viewport};
    if (model::is_any_view_visible(viewport))
    {
        model::Scene storage;
        const model::Scene *const shown{model::scene_to_show(app.state, storage)};
        app.meshes.update(app.state, shown);
        app.scene_view.update(shown, app.state.meshes, app.content.default_material());
        if (const model::Scene *const scene{model::active_scene(app.state)})
        {
            outlined = app.scene_view.entities_of(model::selected_parts(*scene, app.state.selection));
        }
        for (u32 i{0}; i < model::view_count; ++i)
        {
            model::ViewState &view{viewport.views[i]};
            if (!view.is_visible)
            {
                continue;
            }
            update_view_surface(view);
            update_camera_entity(app.cameras[i], view);
            if (view.surface.is_valid())
            {
                frames[count++] = {
                    .surface = view.surface,
                    .info = {.camera_entity = app.cameras[i].get_id()},
                    .outline = {.entities = outlined, .color = ui::linear_color(ui::Color::accent)}};
            }
        }
        request_pick(app);
        transform::update_matrices();
        graphics::scene::prepare();
        app.meshes.destroy_unused();
    }
    const graphics::UiDrawData &ui_data{ui::imgui_backend::render()};
    frames[count++] = {.surface = app.surface, .ui = &ui_data};
    graphics::render_frame({frames.data(), count});
}

auto run_frames(App &app) -> void
{
    const u32 limit{frame_limit()};
    u32 count{0};
    auto last_frame{std::chrono::steady_clock::now()};
    while (platform::pump_events() && !app.window.is_closed())
    {
        const auto now{std::chrono::steady_clock::now()};
        const f32 seconds{std::chrono::duration<f32>{now - last_frame}.count()};
        last_frame = now;
        app.state.frame_stats.add(seconds);
        run_frame(app, model::frame_seconds(seconds));
        ++count;
        if (app.state.is_exit_wanted || (limit != 0 && count >= limit))
        {
            log::info(log::Category::editor, "Quit after {} frames.", count);
            platform::post_quit();
        }
    }
}

}

auto run() -> int
{
    platform::set_current_directory_to_executable_path();
    log::initialize();
    log::open_file("PrimalEditor.log");
    jobs::initialize();

    bool is_started{false};
    {
        App app{};
        running_app = &app;
        is_started = start(app);
        if (is_started)
        {
            run_frames(app);
        }
        stop(app);
        running_app = nullptr;
    }

    const graphics::ValidationStats stats{graphics::validation_stats()};
    const bool is_clean{stats.error_count == 0 && stats.warning_count == 0};
    if (!is_clean)
    {
        log::error(
            log::Category::editor,
            "The renderer's validation reported {} errors and {} warnings.",
            stats.error_count,
            stats.warning_count);
    }
    jobs::shutdown();
    log::shutdown();
    log::close_file();
    return is_started && is_clean ? 0 : 1;
}

}
