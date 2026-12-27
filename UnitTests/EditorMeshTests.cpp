// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EnginePacking.h"
#include "Geometry.h"
#include "Model/AssetFile.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/NewActor.h"
#include "Model/PartComponents.h"
#include "Model/PrefabEdits.h"
#include "Model/ProjectAssets.h"
#include "Model/SceneMeshes.h"
#include "PrimitiveMesh.h"
#include "TestFolder.h"

#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

import primal.jobs;

using namespace primal;

namespace
{

namespace model = editor::model;
using bytes = std::vector<u8>;
using ids = std::vector<id::id_type>;

struct Workers
{
    Workers()
    {
        REQUIRE(jobs::initialize(4));
    }
    ~Workers()
    {
        jobs::shutdown();
    }
    Workers(const Workers &) = delete;
    auto operator=(const Workers &) -> Workers & = delete;
    Workers(Workers &&) = delete;
    auto operator=(Workers &&) -> Workers & = delete;
};

// A cube, once for each submesh.
auto packed_mesh(const u32 submesh_count = 1) -> bytes
{
    auto scene{tools::create_primitive_mesh({.type = tools::PrimitiveMeshType::cube})};
    REQUIRE(scene.has_value());
    tools::LodGroup &group{scene->lod_groups[0]};
    const tools::Mesh mesh{group.meshes[0]};
    group.meshes.resize(submesh_count, mesh);
    tools::process_scene(*scene, {.calculate_normals = 1, .calculate_tangents = 1}, nullptr);
    return tools::pack_geometry_for_engine(scene->lod_groups[0]);
}

auto mesh_owner(const model::Guid &part) -> model::FieldOwner
{
    return {.object = part, .behavior = {}, .component = "render::MeshRenderer"};
}

// A project with assets on disk, and a renderer that only remembers what it was told.
struct Meshes
{
    Meshes()
    {
        std::filesystem::create_directories(folder.path() / "Content");
        state.browser.is_shown = false;
        state.project = model::Project{
            .name = "Ship",
            .file = folder.path() / "Ship.primal",
            .scenes = {{.path = "Scenes/Main.scene", .scene = {.name = "Main"}}}};
    }

    [[nodiscard]] auto scene() const -> const model::Scene &
    {
        return *model::active_scene(state);
    }
    // Returns the asset's GUID.
    auto write(
        const std::string &name,
        const bytes &data,
        const model::AssetKind kind = model::AssetKind::mesh,
        model::Guid guid = model::new_guid()) -> model::Guid
    {
        const std::filesystem::path file{folder.path() / "Content" / (name + ".asset")};
        REQUIRE(model::write_asset(file, {.guid = guid, .kind = kind}, data).has_value());
        // Each a second after the last, whatever the file system's clock can tell apart.
        time += std::chrono::seconds{1};
        std::filesystem::last_write_time(file, time);
        state.assets.is_scan_wanted = true;
        return guid;
    }
    // A part, with the mesh if it is valid.
    auto add(const model::Guid &mesh = {}) -> model::Guid
    {
        model::Actor actor{model::make_actor_of_part("actor::MeshPart")};
        const model::Guid part{actor.parts.front().guid};
        REQUIRE(model::add_actor(state, std::move(actor)).has_value());
        if (mesh.is_valid())
        {
            REQUIRE(model::set_assets(state, std::vector{mesh_owner(part)}, "geometry", mesh).has_value());
        }
        return part;
    }
    [[nodiscard]] auto part(const model::Guid &guid) const -> const model::Part &
    {
        const model::Actor *const actor{model::owner_of(scene(), guid)};
        REQUIRE(actor != nullptr);
        return *std::ranges::find(actor->parts, guid, &model::Part::guid);
    }
    auto update() -> void
    {
        meshes.update(state, model::active_scene(state));
    }
    // Frames until everything is read.
    auto settle() -> void
    {
        model::finish_asset_scan(state);
        update();
        meshes.wait();
        update();
    }
    [[nodiscard]] auto shown(const model::Guid &mesh) const -> id::id_type
    {
        const auto found{state.meshes.find(mesh)};
        return found != state.meshes.end() ? found->second.geometry : id::id_type{id::invalid_id};
    }

    const TestFolder folder;
    std::filesystem::file_time_type time{std::filesystem::file_time_type::clock::now()};
    model::EditorState state{};
    std::vector<bytes> created; // its id is the place in it
    ids destroyed;
    bool refuses{false};
    model::SceneMeshes meshes{
        {.create =
             [this](const std::span<const u8> data)
         {
             created.emplace_back(data.begin(), data.end());
             return refuses ? id::id_type{id::invalid_id} : static_cast<id::id_type>(created.size() - 1);
         },
         .destroy = [this](const id::id_type mesh) { destroyed.push_back(mesh); }}};
};

}

TEST_SUITE_BEGIN("editor meshes");

TEST_CASE("The submeshes in packed geometry are counted")
{
    CHECK(tools::packed_submesh_count(packed_mesh(1)) == 1);
    const bytes three{packed_mesh(3)};
    CHECK(tools::packed_submesh_count(three) == 3);
    for (const size_t size : {size_t{0}, size_t{3}, size_t{4}, size_t{15}, three.size() - 1})
    {
        CAPTURE(size);
        CHECK(tools::packed_submesh_count(std::span{three}.first(size)) == 0);
    }
    CHECK(tools::packed_submesh_count(bytes(64, 0)) == 0);
    CHECK(tools::packed_submesh_count(bytes(64, 0xff)) == 0);

    // Those of all LODs, since a render item needs a material for each.
    auto scene{tools::create_primitive_mesh({.type = tools::PrimitiveMeshType::cube})};
    REQUIRE(scene.has_value());
    tools::LodGroup &group{scene->lod_groups[0]};
    const tools::Mesh mesh{group.meshes[0]};
    group.meshes.resize(3, mesh);
    for (u32 i{0}; i < 3; ++i)
    {
        group.meshes[i].lod_id = i == 0 ? 0 : 1;
        group.meshes[i].lod_threshold = i == 0 ? 0.f : 10.f;
    }
    tools::process_scene(*scene, {.calculate_normals = 1}, nullptr);
    CHECK(tools::packed_submesh_count(tools::pack_geometry_for_engine(group)) == 3);
}

TEST_CASE("A mesh is loaded once for all parts that have it, and destroyed after the last")
{
    const Workers workers;
    Meshes m;
    const bytes data{packed_mesh(2)};
    const model::Guid hull{m.write("Hull", data)};
    const model::Guid first{m.add(hull)};
    m.add(hull);
    m.add();
    m.settle();
    REQUIRE(m.created.size() == 1);
    CHECK(m.created[0] == data);
    CHECK(m.state.meshes == model::shown_meshes{{hull, {.geometry = id::id_type{0}, .submesh_count = 2}}});
    m.settle();
    CHECK(m.created.size() == 1);

    REQUIRE(model::remove_actor(m.state, model::owner_of(m.scene(), first)->guid).has_value());
    m.settle();
    m.meshes.destroy_unused();
    CHECK(m.shown(hull) == id::id_type{0});
    CHECK(m.destroyed.empty());
    m.meshes.update(m.state, nullptr);
    CHECK(m.state.meshes.empty());
    CHECK(m.destroyed.empty()); // the renderer still uses it
    m.meshes.destroy_unused();
    m.meshes.destroy_unused();
    CHECK(m.destroyed == ids{0});
}

TEST_CASE("A mesh that is imported again shows at once, and the old one until then")
{
    const Workers workers;
    Meshes m;
    const model::Guid hull{m.write("Hull", packed_mesh(1))};
    m.add(hull);
    m.settle();
    REQUIRE(m.shown(hull) == id::id_type{0});
    m.write("Hull", packed_mesh(3), model::AssetKind::mesh, hull);
    model::finish_asset_scan(m.state);
    m.update(); // starts reading
    CHECK(m.shown(hull) == id::id_type{0});
    m.meshes.destroy_unused();
    CHECK(m.destroyed.empty());
    m.settle();
    CHECK(m.state.meshes == model::shown_meshes{{hull, {.geometry = id::id_type{1}, .submesh_count = 3}}});
    m.meshes.destroy_unused();
    CHECK(m.destroyed == ids{0});
}

TEST_CASE("A mesh that can't be loaded is tried once, and again when its file changes")
{
    const Workers workers;
    Meshes m;
    m.refuses = true;
    const model::Guid hull{m.write("Hull", packed_mesh())};
    const model::Guid many{m.write("Many", packed_mesh(17))};
    const model::Guid broken{m.write("Broken", bytes(40, 1))};
    m.add(hull);
    m.add(many);
    m.add(broken);
    for (u32 i{0}; i < 3; ++i)
    {
        m.settle();
        CHECK(m.state.meshes.empty());
        CHECK(m.created.size() == 1); // the others aren't given to the renderer
    }
    m.refuses = false;
    m.write("Hull", packed_mesh(), model::AssetKind::mesh, hull);
    m.write("Many", packed_mesh(16), model::AssetKind::mesh, many);
    m.settle();
    CHECK(m.state.meshes.size() == 2);
    CHECK_FALSE(m.state.meshes.contains(broken));
    m.meshes.destroy_unused();
    CHECK(m.destroyed.empty()); // no invalid id
}

TEST_CASE("A mesh is missing only once the library is up to date")
{
    const Workers workers;
    Meshes m;
    const model::Guid hull{m.write("Hull", packed_mesh())};
    const model::Guid wood{m.write("Wood", bytes(8, 1), model::AssetKind::texture)};
    const model::Guid nowhere{model::new_guid()};
    // Of another kind, though its bytes are a mesh. The library can't refuse it yet.
    const model::Guid panel{m.write("Panel", packed_mesh(), model::AssetKind::texture)};
    m.add(hull);
    m.add(nowhere);
    m.add(panel);
    m.update(); // the project was opened just now
    CHECK(m.state.meshes.size() == 3);
    CHECK_FALSE(id::is_valid(m.shown(hull)));
    m.settle();
    CHECK(id::is_valid(m.shown(hull)));
    CHECK_FALSE(m.state.meshes.contains(nowhere));
    CHECK_FALSE(m.state.meshes.contains(panel));
    // It stays missing while the library is read again.
    m.state.assets.is_scan_wanted = true;
    m.update();
    CHECK_FALSE(m.state.meshes.contains(nowhere));

    CHECK_FALSE(model::set_assets(m.state, std::vector{mesh_owner(m.add())}, "geometry", wood).has_value());

    std::filesystem::remove(m.folder.path() / "Content" / "Hull.asset");
    m.state.assets.is_scan_wanted = true;
    m.settle();
    CHECK(m.state.meshes.empty());
    m.write("Hull 2", packed_mesh(), model::AssetKind::mesh, hull);
    m.settle();
    CHECK(id::is_valid(m.shown(hull)));
}

TEST_CASE("Another project's meshes are let go, and clear() leaves nothing")
{
    const Workers workers;
    Meshes m;
    const model::Guid hull{m.write("Hull", packed_mesh())};
    m.add(hull);
    m.settle();
    const std::filesystem::path other{m.folder.path() / "Other"};
    std::filesystem::create_directories(other / "Content");
    // A copy of the project: the same GUID, another file.
    std::filesystem::copy_file(m.folder.path() / "Content" / "Hull.asset", other / "Content" / "Hull.asset");
    std::filesystem::last_write_time(other / "Content" / "Hull.asset", m.time);
    REQUIRE(m.state.project.has_value());
    m.state.project->file = other / "Ship.primal"; // NOLINT(bugprone-unchecked-optional-access): required above
    m.settle();
    CHECK(m.shown(hull) == id::id_type{1});
    m.meshes.destroy_unused();
    CHECK(m.destroyed == ids{0});

    m.write("../Other/Content/Hull", packed_mesh(2), model::AssetKind::mesh, hull);
    model::finish_asset_scan(m.state);
    m.update(); // a job is reading now
    m.meshes.clear(m.state);
    CHECK(m.state.meshes.empty());
    m.meshes.destroy_unused();
    CHECK(m.destroyed == ids{0, 1});
}

TEST_CASE("Choosing a mesh for several parts is one step")
{
    Meshes m;
    const model::Guid hull{model::new_guid()};
    const model::Guid a{m.add()};
    const model::Guid b{m.add()};
    const std::vector owners{mesh_owner(a), mesh_owner(b)};
    REQUIRE(model::set_field(m.state, mesh_owner(b), "visible", "false").has_value());
    const u64 version_before{m.state.history.version()};
    REQUIRE(model::set_assets(m.state, owners, "geometry", hull).has_value());
    CHECK(m.state.history.undo_label() == "Set geometry");
    CHECK(model::mesh_of(m.part(a)) == hull);
    CHECK(model::mesh_of(m.part(b)) == hull);
    const u64 version_set{m.state.history.version()};
    REQUIRE(model::set_assets(m.state, owners, "geometry", hull).has_value());
    CHECK(m.state.history.version() == version_set); // the same again is no step
    REQUIRE(model::undo(m.state));
    CHECK(m.state.history.version() == version_before);
    CHECK_FALSE(model::mesh_of(m.part(a)).is_valid());
    REQUIRE(model::redo(m.state));

    // None: what has nothing else of its own isn't in the scene any more.
    REQUIRE(model::set_assets(m.state, owners, "geometry", {}).has_value());
    CHECK(m.part(a).components.empty());
    REQUIRE(m.part(b).components.size() == 1);
    CHECK(m.part(b).components[0].assets.empty());
    CHECK(m.part(b).components[0].fields.size() == 1);

    const u64 version_after{m.state.history.version()};
    CHECK(model::set_assets(m.state, owners, "materials", hull) == std::unexpected{model::EditError::unknown_field});
    CHECK(model::set_assets(m.state, owners, "visible", hull) == std::unexpected{model::EditError::unknown_field});
    CHECK(m.state.history.version() == version_after);
    // An instance's mesh is its prefab's.
    const model::Guid actor{model::owner_of(m.scene(), a)->guid};
    REQUIRE(model::save_as_prefab(m.state, actor).has_value());
    const std::vector mixed{mesh_owner(b), mesh_owner(model::find_actor(m.scene(), actor)->parts.at(0).guid)};
    const u64 version_prefab{m.state.history.version()};
    CHECK(model::set_assets(m.state, mixed, "geometry", hull) == std::unexpected{model::EditError::from_prefab});
    CHECK(m.state.history.version() == version_prefab);
}

TEST_SUITE_END();
