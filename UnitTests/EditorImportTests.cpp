// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#include "EngineFormatReader.h"
#include "Geometry.h"
#include "ImportTypes.h"
#include "Model/AssetFile.h"
#include "Model/AssetLibrary.h"
#include "Model/BackgroundJob.h"
#include "Model/EditorState.h"
#include "Model/Import.h"
#include "Model/ImportJobs.h"
#include "Model/ImportSettings.h"
#include "Model/PendingFile.h"
#include "Model/ProjectAssets.h"
#include "TestFolder.h"
#include "TestPictures.h"
#include "ToolsCommon.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <ostream> // doctest prints strings with it (MSVC)
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

import primal.jobs;

using namespace primal;

namespace
{

namespace model = editor::model;
using model::ProgressState;
using model::RowState;
using paths = std::vector<std::filesystem::path>;
using strings = std::vector<std::string>;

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

std::atomic<bool> fails_diffuse{false};

// Instead of the GPU: a byte for the map, the number of sources and the mirroring.
auto fake_ibl_map(const std::span<const std::filesystem::path> sources, const tools::IblMap map, const bool mirror)
    -> std::expected<std::vector<u8>, tools::AssetImportError>
{
    if (map == tools::IblMap::diffuse && fails_diffuse)
    {
        return std::unexpected{tools::AssetImportError::no_gpu};
    }
    return std::vector<u8>{
        map == tools::IblMap::diffuse ? u8{'d'} : u8{'s'}, static_cast<u8>(sources.size()), static_cast<u8>(mirror)};
}

// A project in a folder of its own, with sources beside its Content folder.
class Import
{
  public:
    Import()
    {
        fails_diffuse = false;
        state.import.tools.import_ibl_map = fake_ibl_map;
        open("Ship");
    }

    auto open(const std::string &name) -> void
    {
        std::filesystem::create_directories(folder.path() / name / "Content");
        state.browser.is_shown = false;
        state.project = model::Project{.name = name, .file = folder.path() / name / (name + ".primal")};
        update();
    }
    [[nodiscard]] auto content() const -> std::filesystem::path
    {
        return folder.path() / "Ship" / "Content";
    }
    [[nodiscard]] auto art() const -> std::filesystem::path
    {
        return folder.path() / "Ship" / "Art";
    }
    // The test's FBX file with the LOD groups Crate and Panel.
    [[nodiscard]] auto fbx(const std::string &name = "prop.fbx") const -> std::filesystem::path
    {
        std::filesystem::create_directories(art());
        std::filesystem::copy_file(
            std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "ImportTest.fbx",
            art() / name,
            std::filesystem::copy_options::overwrite_existing);
        return art() / name;
    }

    auto update() -> void
    {
        model::update_import(state, 0.f);
        model::finish_imports(state);
        model::finish_asset_scan(state);
    }
    auto add(const paths &files) -> void
    {
        model::open_import(state, files);
        update();
    }
    // Imports what is in the window and returns what each row came to.
    auto run(const bool may_replace = false) -> strings
    {
        state.import.progress.clear();
        REQUIRE(model::start_import(state, may_replace));
        CHECK(!window().is_open);
        update();
        strings results;
        for (const model::ImportProgress &progress : state.import.progress)
        {
            REQUIRE(progress.state != ProgressState::running);
            results.push_back(
                progress.name + (progress.state == ProgressState::done ? " done" : ": " + progress.problem));
        }
        return results;
    }
    // Rows of the pictures as one texture.
    auto add_grouped(const paths &files, const model::TextureImportSettings &settings) -> void
    {
        const size_t first{window().rows.size()};
        add(files);
        while (window().rows.size() > first + 1)
        {
            REQUIRE(model::can_group(window(), first + 1, first));
            model::group_rows(window(), first + 1, first);
        }
        window().rows[first].texture = settings;
    }
    // Makes the assets sky and sky_diffuse_ibl.
    auto make_light(const std::string &name = "sky") -> void
    {
        const std::filesystem::path file{art() / (name + ".bmp")};
        std::filesystem::create_directories(art());
        write_picture(file, 16, 100);
        add({file});
        window().rows.back().texture = light;
        REQUIRE(run() == strings{name + ".bmp done"});
    }

    auto window() -> model::ImportWindow &
    {
        return state.import.window;
    }
    [[nodiscard]] auto targets(const size_t row = 0) const -> strings
    {
        strings names;
        for (const auto &target : model::targets_of(state.assets.library, state.import.window.rows.at(row)))
        {
            names.push_back(target.path + (target.is_there ? target.is_own ? " again" : " replaced" : ""));
        }
        return names;
    }
    [[nodiscard]] auto assets() const -> strings
    {
        strings names;
        for (const auto &asset : state.assets.library.assets())
        {
            names.push_back(asset.path + (asset.problem ? "!" : ""));
        }
        return names;
    }
    [[nodiscard]] auto read(const std::string &path) const -> model::Asset
    {
        const auto asset{model::read_asset(content() / path)};
        REQUIRE(asset);
        return asset.value_or(model::Asset{});
    }
    // Every file in the Content folder that isn't an asset.
    [[nodiscard]] auto leftovers() const -> strings
    {
        strings names;
        for (const auto &entry : std::filesystem::recursive_directory_iterator{content()})
        {
            if (entry.is_regular_file() && entry.path().extension() != model::asset_extension)
            {
                names.push_back(entry.path().filename().string());
            }
        }
        return names;
    }

    static constexpr model::TextureImportSettings light{.shape = tools::TextureShape::cube};
    const TestFolder folder;
    model::EditorState state;
};

auto read_bytes(const std::filesystem::path &file) -> std::string
{
    std::ifstream stream{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{stream}, {}};
}

auto bytes_of(const std::string_view text) -> std::span<const std::byte>
{
    return std::as_bytes(std::span{text});
}

#if PRIMAL_PLATFORM_LINUX
// A trash for the test.
class TrashFolder
{
  public:
    explicit TrashFolder(const std::filesystem::path &folder)
    {
        if (const char *const value{std::getenv("XDG_DATA_HOME")})
        {
            _previous = value;
        }
        std::filesystem::create_directories(folder);
        ::setenv("XDG_DATA_HOME", folder.c_str(), 1);
    }
    ~TrashFolder()
    {
        if (_previous)
        {
            ::setenv("XDG_DATA_HOME", _previous->c_str(), 1);
        }
        else
        {
            ::unsetenv("XDG_DATA_HOME");
        }
    }
    TrashFolder(const TrashFolder &) = delete;
    auto operator=(const TrashFolder &) -> TrashFolder & = delete;
    TrashFolder(TrashFolder &&) = delete;
    auto operator=(TrashFolder &&) -> TrashFolder & = delete;

  private:
    std::optional<std::string> _previous;
};
#endif

}

TEST_SUITE_BEGIN("editor import");

TEST_CASE("A background job says when it is done, and is waited for")
{
    CHECK(model::BackgroundJob{}.is_done());
    const Workers workers;
    std::atomic<bool> may_end{false};
    std::atomic<u32> ended{0};
    const auto work{[&]
                    {
                        while (!may_end)
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds{1});
                        }
                        ++ended;
                    }};
    {
        model::BackgroundJob job{work};
        CHECK(!job.is_done());
        may_end = true;
        job.wait();
        CHECK(job.is_done());
        CHECK(ended == 1);
        job = model::BackgroundJob{work};
        const model::BackgroundJob moved{std::move(job)};
    }
    CHECK(ended == 2);
}

TEST_CASE("Files written together are all replaced, or none")
{
    const TestFolder folder;
    const std::filesystem::path first{folder.path() / "first"};
    const std::filesystem::path added{folder.path() / "added"};
    const std::filesystem::path second{folder.path() / "second"};
    const auto commit{[&]
                      {
                          std::vector<model::PendingFile> files;
                          for (const auto &file : {first, added, second})
                          {
                              auto pending{model::PendingFile::write(file, {bytes_of("new")})};
                              REQUIRE(pending);
                              files.push_back(*std::move(pending));
                          }
                          return model::PendingFile::commit_all(files);
                      }};
    write_text(first, "old");
    // A folder with something in it can't be replaced by a file.
    std::filesystem::create_directories(second / "inside");
    CHECK(!commit());
    CHECK(read_bytes(first) == "old");
    CHECK(!file_exists(added));
    CHECK(std::filesystem::is_directory(second / "inside"));
    CHECK(std::distance(std::filesystem::directory_iterator{folder.path()}, {}) == 2);

    std::filesystem::remove_all(second);
    write_text(second, "old");
    CHECK(commit());
    CHECK(read_bytes(first) == "new");
    CHECK(read_bytes(added) == "new");
    CHECK(read_bytes(second) == "new");
    CHECK(std::distance(std::filesystem::directory_iterator{folder.path()}, {}) == 3);
}

TEST_CASE("Import settings are kept in the asset")
{
    model::AssetInfo info;
    const model::MeshImportSettings mesh{
        .calculate_normals = true,
        .calculate_tangents = false,
        .smoothing_angle = 33.3f,
        .reverse_handedness = true,
        .coalesce_meshes = true};
    const model::LodGroupKey group{.name = "Rotor", .number = 2};
    info.settings = model::settings_json(mesh, group);
    CHECK(model::mesh_settings_of(info) == mesh);
    CHECK(model::lod_group_of(info) == group);
    CHECK(!model::ibl_link_of(info));

    info.kind = model::AssetKind::texture;
    const model::TextureImportSettings texture{
        .shape = tools::TextureShape::cube,
        .format = tools::TextureFormat::bc6h,
        .color_space = tools::ColorSpace::linear,
        .is_normal_map = true,
        .mip_levels = 3,
        .alpha_threshold = 0.1f,
        .cubemap_size = 512,
        .mirror_cubemap = false,
        .prefilter_cubemap = false};
    const model::IblLink link{.map = tools::IblMap::diffuse, .other = model::new_guid()};
    info.settings = model::settings_json(texture, link);
    CHECK(model::texture_settings_of(info) == texture);
    CHECK(model::ibl_link_of(info) == link);
    info.settings = model::settings_json(texture, std::nullopt);
    CHECK(!model::ibl_link_of(info));

    // What can't be has the default.
    info.settings = {{"shape", "ball"}, {"mip_levels", -1}, {"alpha_threshold", "x"}, {"mirror_cubemap", 0}};
    CHECK(model::texture_settings_of(info) == model::TextureImportSettings{});
    info.settings = model::json_value::object();
    CHECK(model::mesh_settings_of(info) == model::MeshImportSettings{});
}

TEST_CASE("An asset is found by its path")
{
    Import import;
    std::filesystem::create_directories(import.content() / "Props");
    REQUIRE(model::write_asset(import.content() / "Props" / "Crate.asset", {.guid = model::new_guid()}, {}));
    import.state.assets.is_scan_wanted = true;
    import.update();
    const model::AssetLibrary &library{import.state.assets.library};
    REQUIRE(library.find_path("props/crate.ASSET") != nullptr);
    CHECK(library.find_path("props/crate.ASSET")->path == "Props/Crate.asset");
    CHECK(library.find_path("Props/Crat.asset") == nullptr);

    // Another project has other assets.
    import.open("Boat");
    CHECK(import.assets().empty());
    import.open("Ship");
    CHECK(import.assets() == strings{"Props/Crate.asset"});
    import.state.project.reset();
    import.update();
    CHECK(import.assets().empty());
}

TEST_CASE("Files become rows of the import window")
{
    Import import;
    const std::filesystem::path model_file{import.fbx()};
    const paths images{write_pictures(import.art(), 1)};
    write_text(import.art() / "notes.txt", "x");
    write_text(import.art() / "broken.FBX", "x");

    model::open_import(import.state, paths{import.art()});
    CHECK(!import.window().is_open);

    import.add(
        {model_file, images[0], images[0], import.art(), import.art() / "notes.txt", import.art() / "broken.FBX"});
    REQUIRE(import.window().is_open);
    REQUIRE(import.window().rows.size() == 4);
    const auto &rows{import.window().rows};
    CHECK(rows[0].kind == model::AssetKind::mesh);
    CHECK(rows[0].state == RowState::ready);
    CHECK(rows[0].groups == strings{"Crate", "Panel"});
    CHECK(import.targets(0) == strings{"prop_Crate.asset", "prop_Panel.asset"});
    CHECK(rows[1].kind == model::AssetKind::texture);
    CHECK(import.targets(1) == strings{"0.asset"});
    CHECK(rows[2].state == RowState::refused);
    CHECK(!rows[2].problem.empty());
    CHECK(rows[3].state == RowState::refused);
    CHECK(rows[3].problem == model::to_message(tools::AssetImportError::bad_source));
    CHECK(import.targets(3).empty());

    // Those that are there aren't added again.
    import.add({images[0], model_file});
    CHECK(rows.size() == 4);

    model::close_import_window(import.window());
    CHECK(!import.window().is_open);
    CHECK(rows.empty());
}

TEST_CASE("The import window needs a project and no other window over it")
{
    Import import;
    const paths images{write_pictures(import.art(), 1)};
    import.state.browser.is_shown = true;
    import.add(images);
    CHECK(!import.window().is_open);
    import.state.browser.is_shown = false;
    const auto project{std::exchange(import.state.project, std::nullopt)};
    import.add(images);
    CHECK(!import.window().is_open);
    import.state.project = project;
    import.add(images);
    CHECK(import.window().is_open);
    // It belongs to its project.
    import.open("Boat");
    CHECK(!import.window().is_open);
    CHECK(import.window().rows.empty());
}

TEST_CASE("Assets are named by their file and LOD group")
{
    const model::AssetLibrary library;
    const auto names{[&](const std::string &file, const strings &groups)
                     {
                         const model::ImportRow row{
                             .sources = {file}, .folder = "Props", .groups = groups, .scanned_coalesced = false};
                         strings result;
                         for (const auto &target : model::targets_of(library, row))
                         {
                             result.push_back(target.path);
                         }
                         return result;
                     }};
    CHECK(names("a/ship.fbx", {"Hull"}) == strings{"Props/ship.asset"});
    CHECK(names("ship.fbx", {"Hull", "Mast"}) == strings{"Props/ship_Hull.asset", "Props/ship_Mast.asset"});
    CHECK(
        names("s.fbx", {"A", "a", "A_2", "A"}) ==
        strings{"Props/s_A.asset", "Props/s_a_2.asset", "Props/s_A_2_2.asset", "Props/s_A_3.asset"});
    CHECK(names("s.fbx", {"a:b", "c/d"}) == strings{"Props/s_a_b.asset", "Props/s_c_d.asset"});
    CHECK(names("aux.fbx", {"A"}) == strings{"Props/_aux.asset"});
}

TEST_CASE("An FBX file is imported as an asset for each LOD group")
{
    const Workers workers;
    Import import;
    import.add({import.fbx()});
    import.window().rows[0].mesh.smoothing_angle = 60.f;
    CHECK(import.run() == strings{"prop.fbx done"});
    CHECK(import.assets() == strings{"prop_Crate.asset", "prop_Panel.asset"});
    CHECK(import.leftovers().empty());

    const model::Asset crate{import.read("prop_Crate.asset")};
    CHECK(crate.info.kind == model::AssetKind::mesh);
    CHECK(crate.info.guid.is_valid());
    CHECK(crate.info.sources == strings{"Art/prop.fbx"});
    CHECK(model::mesh_settings_of(crate.info).smoothing_angle == 60.f);
    CHECK(model::lod_group_of(crate.info).name == "Crate");
    CHECK(test::engine_format::read_geometry(crate.data));
    CHECK(crate.info.guid != import.read("prop_Panel.asset").info.guid);
}

TEST_CASE("The other settings of an import reach its asset")
{
    const auto flags{[](const model::MeshImportSettings &settings)
                     {
                         const tools::GeometryImportSettings geometry{model::geometry_settings(settings)};
                         return std::array{
                             geometry.calculate_normals,
                             geometry.calculate_tangents,
                             geometry.reverse_handedness,
                             geometry.coalesce_meshes};
                     }};
    CHECK(flags({}) == std::array<u8, 4>{0, 1, 0, 0});
    CHECK(flags({.calculate_tangents = false}) == std::array<u8, 4>{0, 0, 0, 0});
    CHECK(flags({.coalesce_meshes = true}) == std::array<u8, 4>{0, 1, 0, 1});
    Import import;
    const auto data{[&](const model::MeshImportSettings &settings)
                    {
                        import.add({import.fbx()});
                        import.window().rows[0].mesh = settings;
                        import.update(); // for the names of the coalesced meshes
                        CHECK(import.run(true) == strings{"prop.fbx done"});
                        return import.read("prop_Crate.asset").data;
                    }};
    const std::vector<u8> plain{data({})};
    CHECK(data({.calculate_normals = true, .smoothing_angle = 0.f}) != plain);
    CHECK(data({.reverse_handedness = true}) != plain);
    CHECK(data({}) == plain);

    const paths images{write_pictures(import.art(), 1)};
    const auto texture{[&](const model::TextureImportSettings &settings)
                       {
                           import.add(images);
                           import.window().rows[0].texture = settings;
                           CHECK(import.run(true) == strings{"0.bmp done"});
                           const auto read{test::engine_format::read_texture(import.read("0.asset").data)};
                           REQUIRE(read);
                           return read.value_or(test::engine_format::Texture{});
                       }};
    CHECK(texture({}).mip_levels == 5);
    CHECK(texture({.mip_levels = 2}).mip_levels == 2);
    CHECK(texture({.format = tools::TextureFormat::rgba8}).format != texture({}).format);
    CHECK(texture({.is_normal_map = true}).format != texture({}).format);
    CHECK(
        texture({.color_space = tools::ColorSpace::srgb}).format !=
        texture({.color_space = tools::ColorSpace::linear}).format);
}

TEST_CASE("Coalescing reads the names of a file again")
{
    const Workers workers;
    Import import;
    import.add({import.fbx()});
    CHECK(import.window().rows[0].scanned_coalesced == false);
    model::set_setting(import.window(), &model::MeshImportSettings::coalesce_meshes, true);
    model::update_import(import.state, 0.f);
    CHECK((import.window().rows[0].state == RowState::scanning || import.state.import.scans.empty()));
    import.update();
    CHECK(import.window().rows[0].state == RowState::ready);
    CHECK(import.window().rows[0].scanned_coalesced == true);
    CHECK(import.window().rows[0].groups == strings{"Crate", "Panel"});
}

TEST_CASE("LOD groups with the same name are told apart by their number")
{
    const strings groups{"Crate", "Panel", "Crate"};
    CHECK(model::find_group(groups, {.name = "Crate", .number = 0}) == 0);
    CHECK(model::find_group(groups, {.name = "Crate", .number = 1}) == 2);
    CHECK(!model::find_group(groups, {.name = "Crate", .number = 2}));
    CHECK(!model::find_group(groups, {.name = "Lid", .number = 0}));
}

TEST_CASE("The list of another project's assets is dropped")
{
    Import import;
    import.make_light();
    REQUIRE(import.assets() == strings{"sky.asset", "sky_diffuse_ibl.asset"});
    model::ProjectAssets &assets{import.state.assets};
    assets.is_scan_wanted = true;
    model::update_assets(import.state);
    REQUIRE(assets.scan);
    // As if another project was opened while the scan ran.
    import.state.project = model::Project{.name = "Other", .file = import.folder.path() / "Other" / "Other.primal"};
    assets.folder = model::content_folder(*import.state.project);
    assets.library = {};
    model::finish_asset_scan(import.state);
    CHECK(import.assets().empty());
}

TEST_CASE("The result of a scan is dropped when its row is gone")
{
    const Workers workers;
    Import import;
    model::open_import(import.state, paths{import.fbx()});
    model::update_import(import.state, 0.f);
    model::close_import_window(import.window());
    import.update();
    CHECK(import.window().rows.empty());
    CHECK(import.state.import.scans.empty());
}

TEST_CASE("Rows that write the same asset clash")
{
    Import import;
    std::filesystem::create_directories(import.art() / "Other");
    write_picture(import.art() / "wood.bmp", 16, 50);
    write_picture(import.art() / "Other" / "Wood.bmp", 16, 80);
    import.add({import.art() / "wood.bmp", import.art() / "Other" / "Wood.bmp"});
    CHECK(model::find_clashes(import.state).size() == 1);
    CHECK(!model::can_start_import(import.state));
    CHECK(!model::start_import(import.state, true));
    CHECK(import.window().is_open);

    import.window().rows[0].is_selected = false;
    CHECK(model::set_import_folder(import.state, import.content() / "Other"));
    CHECK(import.window().rows[0].folder.empty());
    CHECK(import.window().rows[1].folder == "Other");
    CHECK(model::find_clashes(import.state).empty());
    CHECK(import.run() == strings{"wood.bmp done", "Wood.bmp done"});
    CHECK(import.assets() == strings{"Other/Wood.asset", "wood.asset"});
}

TEST_CASE("Choosing a folder doesn't move an asset that is imported again")
{
    Import import;
    import.make_light();
    REQUIRE(model::open_reimport(import.state, "sky.asset"));
    import.window().rows[0].is_selected = true;
    REQUIRE(model::set_import_folder(import.state, import.content() / "Walls"));
    CHECK(import.window().rows[0].folder.empty());
    CHECK(import.targets() == strings{"sky.asset again", "sky_diffuse_ibl.asset again"});
}

TEST_CASE("New assets go into the Content folder only")
{
    Import import;
    import.add(write_pictures(import.art(), 1));
    CHECK(!model::set_import_folder(import.state, import.art()));
    CHECK(!import.window().problem.empty());
    CHECK(import.window().rows[0].folder.empty());
    CHECK(!model::set_import_folder(import.state, import.folder.path() / "Ship" / "ContentOther"));
    CHECK(model::set_import_folder(import.state, import.content() / "A" / "B"));
    CHECK(import.window().problem.empty());
    CHECK(import.window().rows[0].folder == "A/B");
    CHECK(import.targets() == strings{"A/B/0.asset"});
    CHECK(model::set_import_folder(import.state, import.content()));
    CHECK(import.window().rows[0].folder.empty());
}

TEST_CASE("An existing asset is replaced only after a question, and keeps its GUID")
{
    Import import;
    const paths images{write_pictures(import.art(), 1)};
    import.add(images);
    CHECK(import.run() == strings{"0.bmp done"});
    const model::Guid guid{import.read("0.asset").info.guid};

    import.add(images);
    import.window().rows[0].texture.mip_levels = 1;
    CHECK(import.targets() == strings{"0.asset replaced"});
    CHECK(model::find_replaced(import.state) == strings{"0.asset"});
    CHECK(!model::start_import(import.state, false));
    CHECK(import.window().asks_to_replace);
    CHECK(import.window().is_open);
    CHECK(import.run(true) == strings{"0.bmp done"});
    CHECK(!import.window().asks_to_replace);
    CHECK(import.read("0.asset").info.guid == guid);
    CHECK(model::texture_settings_of(import.read("0.asset").info).mip_levels == 1);

    // One that the library hasn't seen yet.
    write_text(import.content() / "new.asset", "x");
    write_picture(import.art() / "new.bmp", 16, 50);
    import.add({import.art() / "new.bmp"});
    CHECK(!model::start_import(import.state, false));
    CHECK(model::find_replaced(import.state) == strings{"new.asset"});
    CHECK(import.run(true) == strings{"new.bmp done"});
    CHECK(import.read("new.asset").info.guid.is_valid());
}

TEST_CASE("A file that fails doesn't stop the others and leaves its old asset")
{
    const Workers workers;
    Import import;
    const paths images{write_pictures(import.art(), 2)};
    import.add(images);
    CHECK(import.run() == strings{"0.bmp done", "1.bmp done"});
    const std::string before{read_bytes(import.content() / "0.asset")};

    import.add(images);
    write_text(images[0], "broken");
    const strings results{import.run(true)};
    REQUIRE(results.size() == 2);
    CHECK(results[0] == "0.bmp: " + std::string{model::to_message(tools::AssetImportError::bad_source)});
    CHECK(results[1] == "1.bmp done");
    CHECK(read_bytes(import.content() / "0.asset") == before);
    CHECK(import.leftovers().empty());
}

TEST_CASE("An asset that can't be written fails the import of its file as a whole")
{
    Import import;
    std::filesystem::create_directories(import.content() / "prop_Panel.asset" / "inside");
    import.add({import.fbx()});
    const strings results{import.run(true)};
    REQUIRE(results.size() == 1);
    CHECK(!results[0].contains("done"));
    CHECK(!file_exists(import.content() / "prop_Crate.asset"));
    CHECK(import.leftovers().empty());
}

TEST_CASE("Progress is shown for a while after the end")
{
    Import import;
    import.add(write_pictures(import.art(), 1));
    CHECK(import.run() == strings{"0.bmp done"});
    model::update_import(import.state, 2.5f);
    CHECK(import.state.import.progress.size() == 1);
    model::update_import(import.state, 1.f);
    CHECK(import.state.import.progress.empty());

    const paths images{write_pictures(import.art(), 1, 16, "x")};
    import.add(images);
    std::filesystem::remove(images[0]);
    CHECK(import.run().size() == 1);
    model::update_import(import.state, 7.f);
    CHECK(import.state.import.progress.size() == 1);
    model::update_import(import.state, 2.f);
    CHECK(import.state.import.progress.empty());
}

TEST_CASE("An import finishes into the project that it started in")
{
    const Workers workers;
    Import import;
    import.add({import.fbx()});
    REQUIRE(model::start_import(import.state, false));
    import.open("Boat");
    CHECK(import.assets().empty());
    CHECK(file_exists(import.content() / "prop_Crate.asset"));
    CHECK(!file_exists(import.folder.path() / "Boat" / "Content" / "prop_Crate.asset"));
    import.open("Ship");
    CHECK(import.assets().size() == 2);
}

TEST_CASE("A new import waits for one that writes the same asset")
{
    const Workers workers;
    static std::atomic<bool> may_end;
    may_end = false;
    Import import;
    import.state.import.tools.import_ibl_map =
        [](const std::span<const std::filesystem::path> sources,
           const tools::IblMap map,
           const bool mirror) -> std::expected<std::vector<u8>, tools::AssetImportError>
    {
        while (!may_end)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        return fake_ibl_map(sources, map, mirror);
    };
    const paths images{write_pictures(import.art(), 1)};
    import.add(images);
    import.window().rows[0].texture = Import::light;
    REQUIRE(model::start_import(import.state, false));
    model::update_import(import.state, 0.f);
    REQUIRE(import.state.import.progress.size() == 1);
    CHECK(import.state.import.progress[0].state == ProgressState::running);

    model::open_import(import.state, images);
    CHECK(model::find_clashes(import.state) == strings{"0.asset"});
    CHECK(!model::start_import(import.state, true));
    may_end = true;
    import.update();
    CHECK(model::find_clashes(import.state).empty());
    CHECK(import.run(true) == strings{"0.bmp done"});
}

TEST_CASE("Selected rows share their settings")
{
    Import import;
    paths files{write_pictures(import.art(), 3)};
    files.push_back(import.fbx());
    import.add(files);
    auto &rows{import.window().rows};
    constexpr auto mips{&model::TextureImportSettings::mip_levels};
    CHECK(!model::shared_setting(import.window(), mips).is_mixed);
    rows[1].texture.mip_levels = 4;
    CHECK(model::shared_setting(import.window(), mips).is_mixed);
    rows[1].is_selected = false;
    CHECK(!model::shared_setting(import.window(), mips).is_mixed);
    model::set_setting(import.window(), mips, 7u);
    CHECK(rows[0].texture.mip_levels == 7);
    CHECK(rows[1].texture.mip_levels == 4);
    CHECK(rows[2].texture.mip_levels == 7);
    CHECK(model::shared_setting(import.window(), mips).value == 7);
    CHECK(rows[3].texture == model::TextureImportSettings{});
    model::set_setting(import.window(), &model::MeshImportSettings::smoothing_angle, 1.f);
    CHECK(rows[3].mesh.smoothing_angle == 1.f);
    CHECK(rows[0].mesh == model::MeshImportSettings{});

    model::remove_selected_rows(import.window());
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].texture.mip_levels == 4);
    CHECK(import.window().is_open);
    rows[0].is_selected = true;
    model::remove_selected_rows(import.window());
    CHECK(!import.window().is_open);
}

TEST_CASE("Images are grouped into one texture")
{
    Import import;
    paths files{write_pictures(import.art(), 4)};
    files.push_back(import.fbx());
    import.add(files);
    model::ImportWindow &window{import.window()};
    const auto names{[&](const size_t row)
                     {
                         std::string text;
                         for (const auto &source : window.rows.at(row).sources)
                         {
                             text += source.stem().string();
                         }
                         return text;
                     }};
    CHECK(!model::can_group(window, 0, 0));
    CHECK(!model::can_group(window, 0, 4)); // the FBX file
    CHECK(!model::can_group(window, 4, 0));
    CHECK(!model::can_group(window, 9, 0));
    model::group_rows(window, 2, 1);
    model::group_rows(window, 0, 1);
    REQUIRE(window.rows.size() == 3);
    CHECK(names(0) == "120");
    CHECK(import.targets() == strings{"1.asset"});
    CHECK(!model::can_group(window, 0, 1)); // a group of its own

    CHECK(!model::can_move_source(window.rows[0], 0, false)); // it names the texture
    CHECK(!model::can_move_source(window.rows[0], 1, true));
    CHECK(!model::can_move_source(window.rows[0], 2, false));
    model::move_source(window, 0, 2, true);
    CHECK(names(0) == "102");
    model::move_source(window, 0, 1, false);
    CHECK(names(0) == "120");

    // A source of a group isn't added again.
    import.add({files[0]});
    CHECK(window.rows.size() == 3);

    window.rows[0].texture.mip_levels = 2;
    window.rows[0].folder = "Walls";
    model::ungroup_source(import.state.import, 0, 1);
    REQUIRE(window.rows.size() == 4);
    CHECK(names(0) == "10");
    CHECK(names(1) == "2");
    CHECK(window.rows[1].texture.mip_levels == 2);
    CHECK(window.rows[1].folder == "Walls");
    CHECK(window.rows[1].id != window.rows[0].id);
    model::remove_source(window, 0, 0);
    CHECK(names(0) == "0");
    model::remove_source(window, 0, 0); // the only one stays
    CHECK(names(0) == "0");
}

TEST_CASE("Grouped images import as an array, a volume or a cube")
{
    const Workers workers;
    Import import;
    import.add_grouped(write_pictures(import.art(), 3, 16, "a"), {});
    import.add_grouped(write_pictures(import.art(), 4, 16, "v"), {.shape = tools::TextureShape::volume});
    import.add_grouped(
        write_pictures(import.art(), 6, 16, "c"), {.shape = tools::TextureShape::cube, .prefilter_cubemap = false});
    CHECK(import.run() == strings{"a0.bmp done", "v0.bmp done", "c0.bmp done"});
    CHECK(import.assets() == strings{"a0.asset", "c0.asset", "v0.asset"});
    CHECK(import.read("a0.asset").info.sources == strings{"Art/a0.bmp", "Art/a1.bmp", "Art/a2.bmp"});
    const auto flags{[&](const std::string &path)
                     {
                         const auto texture{test::engine_format::read_texture(import.read(path).data)};
                         REQUIRE(texture);
                         return std::pair{texture->array_size, texture->flags};
                     }};
    CHECK(flags("a0.asset").first == 3);
    CHECK(flags("v0.asset").first == 4);
    CHECK(flags("c0.asset").first == 6);
    CHECK(flags("v0.asset").second != flags("a0.asset").second);
    CHECK(flags("c0.asset").second != flags("a0.asset").second);
}

TEST_CASE("An environment light is a pair of assets that name each other")
{
    const Workers workers;
    Import import;
    const paths images{write_pictures(import.art(), 1)};
    import.add(images);
    import.window().rows[0].texture = Import::light;
    CHECK(import.targets() == strings{"0.asset", "0_diffuse_ibl.asset"});
    CHECK(import.run() == strings{"0.bmp done"});
    const model::Asset specular{import.read("0.asset")};
    const model::Asset diffuse{import.read("0_diffuse_ibl.asset")};
    CHECK(specular.data == std::vector<u8>{'s', 1, 1});
    CHECK(diffuse.data == std::vector<u8>{'d', 1, 1});
    CHECK(
        model::ibl_link_of(specular.info) ==
        model::IblLink{.map = tools::IblMap::specular, .other = diffuse.info.guid});
    CHECK(
        model::ibl_link_of(diffuse.info) == model::IblLink{.map = tools::IblMap::diffuse, .other = specular.info.guid});
    const model::AssetLibrary &library{import.state.assets.library};
    REQUIRE(library.find_path("0.asset") != nullptr);
    CHECK(model::other_half(library, *library.find_path("0.asset")) == library.find_path("0_diffuse_ibl.asset"));

    // A plain texture with the name of the second half clashes with it.
    std::filesystem::copy_file(images[0], import.art() / "0_diffuse_ibl.bmp");
    import.add({images[0], import.art() / "0_diffuse_ibl.bmp"});
    import.window().rows[0].texture = Import::light;
    CHECK(model::find_clashes(import.state) == strings{"0_diffuse_ibl.asset"});
}

TEST_CASE("The maps of an environment light are made on the GPU")
{
    const Workers workers;
    Import import;
    import.state.import.tools = {};
    import.add_grouped(write_pictures(import.art(), 6, 64, "sky"), Import::light);
    const strings results{import.run()};
    model::shutdown_import(import.state);
    REQUIRE(results.size() == 1);
    if (results[0].contains(model::to_message(tools::AssetImportError::no_gpu)))
    {
        CHECK(import.assets().empty());
        return;
    }
    CHECK(results[0] == "sky0.bmp done");
    const auto texture{[&](const std::string &path)
                       {
                           const auto read{test::engine_format::read_texture(import.read(path).data)};
                           REQUIRE(read);
                           return read.value_or(test::engine_format::Texture{});
                       }};
    CHECK(texture("sky0.asset").array_size == 6);
    CHECK(texture("sky0.asset").width == 256); // whatever size the faces have
    CHECK(texture("sky0_diffuse_ibl.asset").width == 32);
}

TEST_CASE("An environment light is written as a whole or not at all")
{
    const Workers workers;
    Import import;
    import.make_light();
    const std::array files{import.content() / "sky.asset", import.content() / "sky_diffuse_ibl.asset"};
    const std::array before{read_bytes(files[0]), read_bytes(files[1])};

    // The second map can't be made.
    fails_diffuse = true;
    REQUIRE(model::open_reimport(import.state, "sky.asset"));
    import.window().rows[0].texture.mirror_cubemap = false; // the new files would differ
    CHECK(import.run() == strings{"sky.bmp: " + std::string{model::to_message(tools::AssetImportError::no_gpu)}});
    CHECK(read_bytes(files[0]) == before[0]);
    CHECK(read_bytes(files[1]) == before[1]);

    // The second file can't be replaced.
    fails_diffuse = false;
    std::filesystem::remove(files[1]);
    std::filesystem::create_directories(files[1] / "inside");
    import.state.assets.is_scan_wanted = true;
    import.update();
    REQUIRE(model::open_reimport(import.state, "sky.asset"));
    const strings results{import.run(true)};
    REQUIRE(results.size() == 1);
    CHECK(!results[0].contains("done"));
    CHECK(read_bytes(files[0]) == before[0]);
    CHECK(import.leftovers().empty());
}

TEST_CASE("Importing a pair again finds both halves by GUID and keeps them")
{
    const Workers workers;
    Import import;
    import.make_light();
    const model::Guid specular{import.read("sky.asset").info.guid};
    const model::Guid diffuse{import.read("sky_diffuse_ibl.asset").info.guid};
    std::filesystem::create_directories(import.content() / "Sky");
    std::filesystem::rename(import.content() / "sky.asset", import.content() / "Sky" / "day.asset");
    std::filesystem::rename(import.content() / "sky_diffuse_ibl.asset", import.content() / "day.asset");
    import.state.assets.is_scan_wanted = true;
    import.update();

    // Both halves have one name in two folders. Either opens the row of the pair, once.
    REQUIRE(model::open_reimport(import.state, "day.asset"));
    REQUIRE(model::open_reimport(import.state, "Sky/day.asset"));
    REQUIRE(import.window().rows.size() == 1);
    CHECK(import.targets() == strings{"Sky/day.asset again", "day.asset again"});
    CHECK(model::find_clashes(import.state).empty());
    CHECK(model::find_replaced(import.state).empty());
    import.window().rows[0].texture.mirror_cubemap = false;
    CHECK(import.run() == strings{"sky.bmp done"});
    CHECK(import.assets() == strings{"Sky/day.asset", "day.asset"});
    CHECK(import.read("Sky/day.asset").info.guid == specular);
    CHECK(import.read("day.asset").info.guid == diffuse);
    CHECK(!model::texture_settings_of(import.read("day.asset").info).mirror_cubemap);
    CHECK(import.read("day.asset").data == std::vector<u8>{'d', 1, 0});

    // Without its other half, a diffuse map doesn't say what it is made with.
    std::filesystem::remove(import.content() / "Sky" / "day.asset");
    import.state.assets.is_scan_wanted = true;
    import.update();
    CHECK(!model::open_reimport(import.state, "day.asset"));
    CHECK(!import.state.problem.empty());
    CHECK(!import.window().is_open);
}

TEST_CASE("Prefiltering doesn't take another pair's half without a question")
{
    const Workers workers;
    Import import;
    // A plain cube with the name that would belong to the pair's half.
    import.make_light();
    const model::Guid old_diffuse{import.read("sky_diffuse_ibl.asset").info.guid};
    std::filesystem::rename(import.content() / "sky.asset", import.content() / "evening.asset");
    import.state.assets.is_scan_wanted = true;
    import.update();
    import.add_grouped(
        write_pictures(import.art(), 6, 16, "f"), {.shape = tools::TextureShape::cube, .prefilter_cubemap = false});
    CHECK(import.run() == strings{"f0.bmp done"});
    std::filesystem::rename(import.content() / "f0.asset", import.content() / "sky.asset");
    import.state.assets.is_scan_wanted = true;
    import.update();

    REQUIRE(model::open_reimport(import.state, "sky.asset"));
    CHECK(import.targets() == strings{"sky.asset again"});
    model::set_setting(import.window(), &model::TextureImportSettings::prefilter_cubemap, true);
    CHECK(import.targets() == strings{"sky.asset again", "sky_diffuse_ibl.asset replaced"});
    CHECK(!model::start_import(import.state, false));
    CHECK(model::find_replaced(import.state) == strings{"sky_diffuse_ibl.asset"});
    CHECK(import.run(true) == strings{"f0.bmp done"});
    CHECK(import.read("sky_diffuse_ibl.asset").info.guid == old_diffuse);
    // The other pair lost its half, and makes a new one when it is imported again.
    const model::AssetLibrary &library{import.state.assets.library};
    REQUIRE(library.find_path("evening.asset") != nullptr);
    CHECK(model::other_half(library, *library.find_path("evening.asset")) == nullptr);
    REQUIRE(model::open_reimport(import.state, "evening.asset"));
    CHECK(import.targets() == strings{"evening.asset again", "evening_diffuse_ibl.asset"});
}

TEST_CASE("Without prefiltering, the diffuse half of the old pair goes to the trash")
{
    const Workers workers;
    Import import;
#if PRIMAL_PLATFORM_LINUX
    const TrashFolder trash{import.folder.path() / "data"};
#endif
    import.make_light();
    const model::Guid guid{import.read("sky.asset").info.guid};
    REQUIRE(model::open_reimport(import.state, "sky.asset"));
    // A failure keeps the half.
    model::set_setting(import.window(), &model::TextureImportSettings::prefilter_cubemap, false);
    const std::string picture{read_bytes(import.art() / "sky.bmp")};
    write_text(import.art() / "sky.bmp", "broken");
    CHECK(import.run().front() != "sky.bmp done");
    CHECK(import.assets().size() == 2);

    write_text(import.art() / "sky.bmp", picture);
    REQUIRE(model::open_reimport(import.state, "sky.asset"));
    model::set_setting(import.window(), &model::TextureImportSettings::shape, tools::TextureShape::flat);
    CHECK(import.run() == strings{"sky.bmp done"});
    CHECK(import.assets() == strings{"sky.asset"});
    CHECK(import.read("sky.asset").info.guid == guid);
    CHECK(!model::ibl_link_of(import.read("sky.asset").info));
}

TEST_CASE("A mesh is imported again without the other LOD groups of its file")
{
    const Workers workers;
    Import import;
    import.add({import.fbx()});
    CHECK(import.run() == strings{"prop.fbx done"});
    const std::string crate{read_bytes(import.content() / "prop_Crate.asset")};
    const model::Guid guid{import.read("prop_Panel.asset").info.guid};
    std::filesystem::create_directories(import.content() / "Doors");
    std::filesystem::rename(import.content() / "prop_Panel.asset", import.content() / "Doors" / "door.asset");
    import.state.assets.is_scan_wanted = true;
    import.update();

    REQUIRE(model::open_reimport(import.state, "Doors/door.asset"));
    import.update();
    REQUIRE(import.window().rows.size() == 1);
    CHECK(import.targets() == strings{"Doors/door.asset again"});
    model::set_setting(import.window(), &model::MeshImportSettings::smoothing_angle, 12.f);
    CHECK(import.run() == strings{"prop.fbx done"});
    CHECK(read_bytes(import.content() / "prop_Crate.asset") == crate);
    const model::Asset door{import.read("Doors/door.asset")};
    CHECK(door.info.guid == guid);
    CHECK(model::lod_group_of(door.info).name == "Panel");
    CHECK(model::mesh_settings_of(door.info).smoothing_angle == 12.f);

    // The file can be imported beside it: that is another row.
    REQUIRE(model::open_reimport(import.state, "Doors/door.asset"));
    import.add({import.fbx()});
    CHECK(import.window().rows.size() == 2);
    model::close_import_window(import.window());

    // A group that the file doesn't have.
    model::Asset lost{door};
    lost.info.settings["group"] = "Window";
    REQUIRE(model::write_asset(import.content() / "Doors" / "door.asset", lost.info, lost.data));
    import.state.assets.is_scan_wanted = true;
    import.update();
    REQUIRE(model::open_reimport(import.state, "Doors/door.asset"));
    import.update();
    CHECK(import.window().rows[0].state == RowState::refused);
    CHECK(import.window().rows[0].problem.contains("Window"));
    CHECK(!model::can_start_import(import.state));
}

TEST_CASE("An asset with a source that was moved can get a new one")
{
    Import import;
    paths images{write_pictures(import.art(), 2)};
    import.add_grouped(images, {});
    CHECK(import.run() == strings{"0.bmp done"});
    const model::Guid guid{import.read("0.asset").info.guid};
    std::filesystem::rename(images[0], import.art() / "moved.bmp");
    REQUIRE(model::open_reimport(import.state, "0.asset"));
    const model::ImportRow &row{import.window().rows[0]};
    CHECK(row.state == RowState::refused);
    CHECK(row.problem.contains("0.bmp"));
    CHECK(!model::can_start_import(import.state));
    model::replace_source(import.window(), row.id, 0, import.art() / "moved.bmp");
    CHECK(row.state == RowState::ready);
    CHECK(row.problem.empty());
    // The first image of an asset that is there doesn't name it.
    CHECK(model::can_move_source(row, 1, true));
    model::move_source(import.window(), 0, 1, true);
    CHECK(import.targets() == strings{"0.asset again"});
    CHECK(import.run() == strings{"1.bmp done"});
    CHECK(import.assets() == strings{"0.asset"});
    CHECK(import.read("0.asset").info.guid == guid);
    CHECK(import.read("0.asset").info.sources == strings{"Art/1.bmp", "Art/moved.bmp"});
}

TEST_CASE("An asset without sources can't be imported again")
{
    Import import;
    REQUIRE(model::write_asset(import.content() / "a.asset", {.guid = model::new_guid()}, {}));
    write_text(import.content() / "b.asset", "x");
    import.state.assets.is_scan_wanted = true;
    import.update();
    for (const char *const path : {"a.asset", "b.asset", "c.asset"})
    {
        CAPTURE(path);
        import.state.problem.clear();
        CHECK(!model::open_reimport(import.state, path));
        CHECK(!import.state.problem.empty());
        CHECK(!import.window().is_open);
    }
}

TEST_SUITE_END();
