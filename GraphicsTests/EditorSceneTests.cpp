// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Readback.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Model/AssetFile.h"
#include "Model/EditorContent.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/GizmoDrag.h"
#include "Model/Import.h"
#include "Model/NewActor.h"
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/ProjectActions.h"
#include "Model/ProjectAssets.h"
#include "Model/SceneMeshes.h"
#include "Model/SceneView.h"
#include "Model/ViewportPicking.h"
#include "TestFolder.h"
#include "TestMeshes.h"
#include "TestSession.h"

#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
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
    model::SceneMeshes meshes;
    model::SceneView view;
    graphics::Surface surface;
    game_entity::EntityId camera;
    bool is_outline_shown{false};
    std::filesystem::file_time_type time{std::filesystem::file_time_type::clock::now()};

    // An empty project in the folder.
    auto open_project(const std::filesystem::path &folder) -> void
    {
        std::filesystem::create_directories(folder / "Content");
        state.browser.is_shown = false;
        state.history = {};
        state.selection = {};
        state.project = model::Project{
            .name = "Ship",
            .file = folder / "Ship.primal",
            .scenes = {{.path = "Scenes/Main.scene", .scene = model::make_scene("Main")}}};
    }
    // As an import does. The same GUID: the asset is replaced.
    auto write_cube(const model::Guid &guid, const f32 size) -> void
    {
        REQUIRE(state.project.has_value());
        const std::filesystem::path file{
            model::content_folder(*state.project) / "Cube.asset"}; // NOLINT(bugprone-unchecked-optional-access)
        REQUIRE(
            model::write_asset(file, {.guid = guid, .kind = model::AssetKind::mesh}, graphics_test::packed_cube(size))
                .has_value());
        time += std::chrono::seconds{1}; // whatever the file system's clock can tell apart
        std::filesystem::last_write_time(file, time);
        state.assets.is_scan_wanted = true;
    }
    auto set_mesh(const model::Guid &part, const model::Guid &mesh) -> void
    {
        const std::vector<model::FieldOwner> owners{
            {.object = part, .behavior = {}, .component = "render::MeshRenderer"}};
        REQUIRE(model::set_assets(state, owners, "geometry", mesh).has_value());
    }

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
        // The picture is of the first frame, so everything has to be read by then.
        model::Scene storage;
        model::finish_asset_scan(state);
        meshes.update(state, model::scene_to_show(state, storage));
        meshes.wait();
        for (u32 i{0}; i < graphics::frame_buffer_count + 1; ++i)
        {
            graphics_test::pump_events();
            const model::Scene *const shown{model::scene_to_show(state, storage)};
            meshes.update(state, shown);
            view.update(shown, state.meshes, content.default_material());
            graphics::scene::prepare();
            meshes.destroy_unused();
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
    const TestFolder folder;
    model::EditorState &state{viewport.state};
    viewport.open_project(folder.path());
    const model::Guid mesh{model::new_guid()};
    viewport.write_cube(mesh, 1.f);
    const std::vector<u8> empty{viewport.take_picture()};
    REQUIRE(model::add_actor(state, model::make_actor_of_part("actor::MeshPart")).has_value());
    CHECK(viewport.take_picture() == empty); // it has no mesh yet
    const model::Guid part{model::active_scene(state)->actors.back().parts.front().guid};
    viewport.set_mesh(part, mesh);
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

    // The asset is imported again, and the scene doesn't change.
    viewport.write_cube(mesh, 2.f);
    const std::vector<u8> larger{viewport.take_picture()};
    CHECK(larger != cube);
    viewport.is_outline_shown = true;
    viewport.click(width / 2, height / 2);
    CHECK(state.selection == model::select_actor(actor));
    CHECK(viewport.take_picture() != outlined);
    viewport.is_outline_shown = false;
    viewport.write_cube(mesh, 1.f);
    CHECK(viewport.take_picture() == cube);

    REQUIRE(model::undo(state)); // the mesh
    CHECK(viewport.take_picture() == empty);
    REQUIRE(model::undo(state));
    CHECK(viewport.take_picture() == empty);
}

// From the FBX file to the picture, as with the Import window.
auto run_import(Viewport &viewport) -> void
{
    const TestFolder folder;
    model::EditorState &state{viewport.state};
    viewport.open_project(folder.path());
    const std::vector<u8> empty{viewport.take_picture()};
    const auto wait{[&]
                    {
                        model::update_import(state, 0.f);
                        model::finish_imports(state);
                        model::finish_asset_scan(state);
                    }};
    const std::vector files{std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "ImportTest.fbx"};
    model::open_import(state, files);
    wait();
    REQUIRE(model::start_import(state, false));
    wait();
    REQUIRE(state.import.progress.size() == 1);
    CHECK(state.import.progress[0].problem == std::string{});
    REQUIRE_FALSE(state.assets.library.assets().empty());
    for (const model::LibraryAsset &asset : state.assets.library.assets())
    {
        CAPTURE(asset.path);
        const auto actor{model::add_actor(state, model::make_actor_of_part("actor::MeshPart"))};
        REQUIRE(actor.has_value());
        viewport.set_mesh(model::active_scene(state)->actors.back().parts.front().guid, asset.info.guid);
        const std::vector<u8> picture{viewport.take_picture()};
        CHECK(graphics::scene::stats().visible_render_items > 0);
        const auto differs{std::ranges::mismatch(picture, empty)};
        REQUIRE(differs.in1 != picture.end());
        const auto pixel{static_cast<u32>((differs.in1 - picture.begin()) / 4)};
        state.selection = {};
        viewport.click(pixel % width, pixel / width);
        CHECK(state.selection == model::select_actor(*actor));
        REQUIRE(model::undo(state));
        REQUIRE(model::undo(state));
    }
    CHECK(viewport.take_picture() == empty);
}

// Two instances to the left and right of the middle, before and after an edit of their prefab.
auto run_prefab(Viewport &viewport) -> void
{
    const TestFolder folder;
    model::EditorState &state{viewport.state};
    viewport.open_project(folder.path());
    const model::Guid mesh{model::new_guid()};
    viewport.write_cube(mesh, 1.f);
    const std::vector<u8> empty{viewport.take_picture()};
    const auto box{model::add_actor(state, model::make_actor_of_part("actor::MeshPart"))};
    REQUIRE(box.has_value());
    viewport.set_mesh(model::active_scene(state)->actors.back().parts.front().guid, mesh);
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
    viewport.set_mesh(*part, mesh);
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
        run_import(viewport);

        viewport.view.clear();
        viewport.meshes.clear(viewport.state);
        graphics::scene::prepare();
        viewport.meshes.destroy_unused();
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
    CHECK_FALSE(id::is_valid(content.default_material()));
}

TEST_SUITE_END();
