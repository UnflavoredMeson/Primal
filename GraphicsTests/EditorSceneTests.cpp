// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Readback.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Model/EditorContent.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/GizmoDrag.h"
#include "Model/NewActor.h"
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/ProjectActions.h"
#include "Model/SceneView.h"
#include "Model/ViewportPicking.h"
#include "TestSession.h"

#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <utility>
#include <vector>

using namespace primal;
using namespace primal::editor;

// The editor's scene as the viewport shows it, without its UI: the picture follows the edits and their undo.

namespace
{

constexpr u32 width{240};
constexpr u32 height{160};

struct Viewport
{
    model::EditorState state{};
    model::EditorContent content;
    model::SceneView view;
    graphics::Surface surface;
    game_entity::EntityId camera;
    bool is_outline_shown{false};

    // Selects as the app does: the answer comes while the frames of the next picture are rendered.
    auto click(const u32 x, const u32 y) -> void
    {
        REQUIRE(
            graphics::request_pick(
                surface.get_id(),
                x,
                y,
                [this](const id::id_type entity) { model::answer_pick(state, view, {}, entity); }));
        static_cast<void>(take_picture());
    }

    auto take_picture() -> std::vector<u8>
    {
        std::vector<u8> picture;
        REQUIRE(
            graphics::request_readback(
                surface.get_id(),
                [&](const graphics::ReadbackImage &image) { picture = graphics::to_rgba8_srgb(image); }));
        for (u32 i{0}; i < graphics::frame_buffer_count + 1; ++i)
        {
            graphics_test::pump_events();
            model::Scene storage;
            view.update(model::scene_to_show(state, storage), content.placeholder());
            graphics::scene::prepare();
            std::vector<id::id_type> outlined;
            if (is_outline_shown)
            {
                outlined = view.entities_of(model::selected_parts(*model::active_scene(state), state.selection));
            }
            const graphics::SurfaceFrame frame{
                .surface = surface,
                .info = {.camera_entity = id::id_type{camera}},
                .outline = {.entities = outlined, .color = {.x = 1.f, .y = 0.f, .z = 0.f, .w = 1.f}}};
            graphics::render_frame({&frame, 1});
        }
        REQUIRE(picture.size() == size_t{width} * height * 4);
        return picture;
    }
};

auto red_at(const std::vector<u8> &picture, const u32 x, const u32 y) -> u32
{
    return picture[(size_t{y} * width + x) * 4];
}

// The first byte of the pixel in the middle.
constexpr size_t middle{(size_t{height / 2} * width + width / 2) * 4};

auto run(Viewport &viewport) -> void
{
    model::EditorState &state{viewport.state};
    state.project = model::Project{
        .name = "Ship",
        .file = "Ship.primal",
        .scenes = {{.path = "Scenes/Main.scene", .scene = model::make_scene("Main")}}};
    const std::vector<u8> empty{viewport.take_picture()};
    REQUIRE(model::add_actor(state, model::make_actor_of_part("actor::MeshPart")).has_value());
    const std::vector<u8> cube{viewport.take_picture()};
    CHECK(graphics::scene::stats().visible_render_items == 1);
    CHECK(graphics::scene::stats().lights == 1);
    // A meter wide around the origin: in the middle of the picture, not in its corner, lit and gray.
    CHECK(cube[middle] != empty[middle]);
    CHECK(cube[middle] == cube[middle + 1]);
    CHECK(cube[middle] == cube[middle + 2]);
    CHECK(red_at(cube, 4, 4) == red_at(empty, 4, 4));

    // A click on it and beside it, and what the outline changes.
    const model::Guid actor{model::active_scene(state)->actors.back().guid};
    state.selection = {};
    viewport.click(width / 2, height / 2);
    CHECK(state.selection == model::select_actor(actor));
    viewport.is_outline_shown = true;
    const std::vector<u8> outlined{viewport.take_picture()};
    CHECK(outlined != cube);
    CHECK(outlined[middle] == cube[middle]);
    CHECK(std::ranges::contains(outlined, u8{0})); // red has no blue, and the scene has some everywhere
    viewport.click(4, 4);
    CHECK(state.selection == model::Selection{});
    CHECK(viewport.take_picture() == cube);
    viewport.is_outline_shown = false;
    state.selection = model::select_actor(actor);

    // A drag of the gizmo to the side.
    const model::Guid target{model::gizmo_target(state).value_or(model::Guid{})};
    REQUIRE(target.is_valid());
    math::m4x4 matrix{model::gizmo_matrix(*model::active_scene(state), target)};
    model::begin_gizmo_drag(state);
    matrix._41 += 2.f;
    model::update_gizmo_drag(state, matrix, false);
    model::end_gizmo_drag(state);
    const std::vector<u8> moved{viewport.take_picture()};
    CHECK(moved != cube);
    CHECK(moved[middle] == empty[middle]);
    REQUIRE(model::undo(state));
    CHECK(viewport.take_picture() == cube);
    REQUIRE(model::redo(state));
    CHECK(viewport.take_picture() == moved);
    REQUIRE(model::undo(state));

    // The scene's own light, and no other.
    const model::Guid light{model::active_scene(state)->actors[0].guid};
    REQUIRE(model::set_actor_enabled(state, light, false).has_value());
    const std::vector<u8> dark{viewport.take_picture()};
    CHECK(graphics::scene::stats().lights == 0);
    CHECK(dark[middle] + 40 < cube[middle]);
    REQUIRE(model::undo(state));
    CHECK(viewport.take_picture() == cube);
    REQUIRE(model::undo(state));
    CHECK(viewport.take_picture() == empty);
}

// Two instances to the left and right of the middle, before and after an edit of their prefab.
auto run_prefab(Viewport &viewport) -> void
{
    const std::filesystem::path folder{std::filesystem::temp_directory_path() / "primal-prefab-picture"};
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    model::EditorState &state{viewport.state};
    state.history = {};
    state.selection = {};
    state.project = model::Project{
        .name = "Ship",
        .file = folder / "Ship.primal",
        .scenes = {{.path = "Scenes/Main.scene", .scene = model::make_scene("Main")}}};
    const std::vector<u8> empty{viewport.take_picture()};
    const auto box{model::add_actor(state, model::make_actor_of_part("actor::MeshPart"))};
    REQUIRE(box.has_value());
    const auto prefab{model::save_as_prefab(state, *box)};
    REQUIRE(prefab.has_value());
    REQUIRE(
        model::set_transform(
            state, model::active_scene(state)->actors.at(1).parts.at(0).guid, {.position = {.x = -1.2f}})
            .has_value());
    model::end_merge(state);
    REQUIRE(model::add_instance(state, *prefab, {.x = 1.2f}).has_value());
    const std::vector<u8> two{viewport.take_picture()};
    CHECK(graphics::scene::stats().visible_render_items == 2);
    CHECK(two[middle] == empty[middle]);

    // The prefab alone, lit by a light that isn't in it.
    REQUIRE(model::open_prefab(state, *prefab).has_value());
    const std::vector<u8> alone{viewport.take_picture()};
    CHECK(graphics::scene::stats().visible_render_items == 1);
    CHECK(graphics::scene::stats().lights == 1);
    CHECK(alone[middle] > 40);
    CHECK(alone[middle] != empty[middle]);
    // A second box above the first.
    const model::Guid edited{model::active_scene(state)->actors.at(0).guid};
    const auto part{model::add_part(state, edited, {}, "actor::MeshPart")};
    REQUIRE(part.has_value());
    REQUIRE(model::set_transform(state, *part, {.position = {.y = 1.1f}}).has_value());
    REQUIRE(model::save_opened_prefab(state));
    model::close_prefab(state);
    const std::vector<u8> four{viewport.take_picture()};
    CHECK(graphics::scene::stats().visible_render_items == 4);
    CHECK(four != two);

    // Undo takes back the placing, not the prefab.
    REQUIRE(model::undo(state));
    static_cast<void>(viewport.take_picture());
    CHECK(graphics::scene::stats().visible_render_items == 2);
    REQUIRE(model::redo(state));
    CHECK(viewport.take_picture() == four);
    std::filesystem::remove_all(folder);
}

}

TEST_SUITE_BEGIN("editor scene");

TEST_CASE("the viewport's picture follows edits and their undo")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    {
        Viewport viewport{};
        REQUIRE(viewport.content.load("shaders/EditorDefault.shaderpack", graphics_test::platform()).has_value());
        viewport.surface = graphics::create_offscreen_surface(width, height);
        REQUIRE(viewport.surface.is_valid());
        const game_entity::Entity camera{graphics_test::create_entity({.x = 0.f, .y = 1.5f, .z = -4.f}, {.x = 0.36f})};
        game_entity::world().add(
            camera.get_id(), render::Camera{.aspect_ratio = static_cast<f32>(width) / static_cast<f32>(height)});
        viewport.camera = camera.get_id();

        run(viewport);
        run_prefab(viewport);

        viewport.view.clear();
        graphics::scene::prepare();
        viewport.content.unload();
        game_entity::remove(camera.get_id());
        graphics::remove_surface(viewport.surface.get_id());
    }
    session.shutdown_and_check();
}

TEST_CASE("a missing shader pack is an error, not a crash")
{
    model::EditorContent content{};
    const auto result{content.load("shaders/there is none.shaderpack", graphics_test::platform())};
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == model::EditorContentError::no_shaders);
    CHECK_FALSE(id::is_valid(content.placeholder().geometry));
}

TEST_SUITE_END();
