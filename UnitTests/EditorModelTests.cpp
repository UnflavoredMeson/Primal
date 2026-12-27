// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "Model/EditorCamera.h"
#include "Model/EditorSettings.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/FrameStats.h"
#include "Model/JsonFile.h"
#include "Model/LogView.h"
#include "Model/NewProject.h"
#include "Model/PathText.h"
#include "Model/Project.h"
#include "Model/ProjectActions.h"
#include "Model/RecentProjects.h"
#include "Model/ViewMath.h"
#include "Platform/Platform.h"
#include "TestFolder.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using namespace primal;

namespace
{

namespace model = editor::model;

auto check_near(const math::v3 a, const math::v3 b, const f32 tolerance = 1e-3f) -> void
{
    CHECK(std::abs(a.x - b.x) <= tolerance);
    CHECK(std::abs(a.y - b.y) <= tolerance);
    CHECK(std::abs(a.z - b.z) <= tolerance);
}

auto open_name(const model::EditorState &state) -> std::string
{
    return state.project ? state.project->name : std::string{};
}

}

TEST_SUITE_BEGIN("editor_model");

TEST_CASE("camera: orbit keeps the focus, look keeps the eye")
{
    model::EditorCamera camera{};
    camera.focus = {.x = 1.f, .y = 2.f, .z = 3.f};
    camera.orbit(0.7f, 0.2f);
    check_near(camera.focus, {.x = 1.f, .y = 2.f, .z = 3.f});
    const math::v3 eye{camera.position()};
    camera.look(0.5f, -0.3f);
    check_near(camera.position(), eye);
    CHECK(camera.focus.x != doctest::Approx(1.f));
}

TEST_CASE("camera: the pitch stops before straight up and down")
{
    model::EditorCamera camera{};
    camera.orbit(0.f, 100.f);
    CHECK(camera.front().y == doctest::Approx(std::sin(math::half_pi - 0.01f)));
    CHECK(camera.up().y > 0.f);
    camera.orbit(0.f, -100.f);
    CHECK(camera.front().y == doctest::Approx(-std::sin(math::half_pi - 0.01f)));
    CHECK(camera.up().y > 0.f);
}

TEST_CASE("camera: the rotation turns +Z to the front")
{
    using namespace math;
    model::EditorCamera camera{};
    camera.orbit(0.9f, 0.6f);
    check_near(to_v3(rotate3(load(v3{.x = 0.f, .y = 0.f, .z = 1.f}), load(camera.orientation))), camera.front());
}

TEST_CASE("camera: flying, panning and dragging go the way they show")
{
    model::EditorCamera camera{};
    const math::v2 size{.x = 800.f, .y = 600.f};
    const math::v3 point{camera.focus};
    const auto on_screen{
        [&]
        {
            const auto pixel{model::project_point(camera.view_projection(size.x / size.y), point, size)};
            REQUIRE(pixel.has_value());
            return *pixel;
        }};
    const math::v2 center{on_screen()};
    CHECK(center.x == doctest::Approx(400.f).epsilon(0.001));
    CHECK(center.y == doctest::Approx(300.f).epsilon(0.001));
    // Moving right moves the world left, and up moves it down (y is down on the screen).
    camera.pan(1.f, 0.f);
    CHECK(on_screen().x < center.x);
    camera.pan(-1.f, 1.f);
    CHECK(on_screen().y > center.y);
    camera.pan(0.f, -1.f);
    const f32 distance{camera.distance};
    const math::v3 eye{camera.position()};
    camera.fly({.x = 0.f, .y = 0.f, .z = 1.f}, 0.5f);
    const math::v3 moved{camera.position()};
    const math::v3 front{camera.front()};
    const f32 step{camera.fly_speed * 0.5f};
    check_near(moved, {.x = eye.x + front.x * step, .y = eye.y + front.y * step, .z = eye.z + front.z * step});
    CHECK(camera.distance == distance);
}

TEST_CASE("camera: zoom and the fly speed have limits")
{
    model::EditorCamera camera{};
    camera.zoom(10'000.f);
    CHECK(camera.distance > 0.f);
    camera.zoom(-100'000.f);
    CHECK(std::isfinite(camera.distance));
    camera.set_fly_speed(-1.f);
    CHECK(camera.fly_speed == model::EditorCamera::min_fly_speed);
    camera.set_fly_speed(1e30f);
    CHECK(camera.fly_speed == model::EditorCamera::max_fly_speed);
}

TEST_CASE("view math: a line that goes behind the camera is cut, one behind it is left out")
{
    const model::EditorCamera camera{};
    const math::v2 size{.x = 800.f, .y = 600.f};
    const math::m4x4 view_projection{camera.view_projection(size.x / size.y)};
    const math::v3 eye{camera.position()};
    const math::v3 front{camera.front()};
    const auto along{
        [&](const f32 distance) -> math::v3
        {
            return {
                .x = eye.x + front.x * distance + 0.1f,
                .y = eye.y + front.y * distance,
                .z = eye.z + front.z * distance};
        }};
    CHECK_FALSE(model::project_point(view_projection, along(-5.f), size).has_value());
    CHECK_FALSE(model::project_line(view_projection, along(-5.f), along(-1.f), size).has_value());
    const auto line{model::project_line(view_projection, along(-5.f), along(5.f), size)};
    REQUIRE(line.has_value());
    const math::v2 start{line.value_or(std::array<math::v2, 2>{})[0]};
    CHECK(std::isfinite(start.x));
    CHECK(std::isfinite(start.y));
}

TEST_CASE("frame time: a frame that a dialog held doesn't count in full")
{
    CHECK(model::frame_seconds(0.016f) == 0.016f);
    CHECK(model::frame_seconds(90.f) == 0.1f);
    CHECK(model::frame_seconds(-1.f) == 0.f);
}

TEST_CASE("log view: filters by level, category and text, and splits lines")
{
    model::LogView view{};
    view.update();
    view.clear();
    log::info(log::Category::editor, "Opened the Viewport");
    log::warning(log::Category::content, "first line\nsecond LINE");
    CHECK(view.update() == 2);
    CHECK(view.messages().size() == 2);
    model::LogFilter filter{};
    const auto all{view.rows(filter)};
    REQUIRE(all.size() == 3);
    CHECK(all[0].text == "Opened the Viewport");
    CHECK(all[1].text == "first line");
    CHECK(all[1].is_first);
    CHECK(all[2].text == "second LINE");
    CHECK_FALSE(all[2].is_first);

    filter.text = "VIEWPORT";
    CHECK(view.rows(filter).size() == 1);
    filter.text = "second line"; // a message shows whole when a part matches
    CHECK(view.rows(filter).size() == 2);
    filter = {};
    filter.levels[std::to_underlying(log::Level::warning)] = false;
    CHECK(view.rows(filter).size() == 1);
    filter = {};
    filter.categories[std::to_underlying(log::Category::editor)] = false;
    CHECK(view.rows(filter).size() == 2);

    // New messages show in a filtered list, and cleared ones never come back.
    log::info(log::Category::content, "more");
    CHECK(view.update() == 1);
    CHECK(view.rows(filter).size() == 3);
    view.clear();
    CHECK(view.rows(filter).empty());
    CHECK(view.update() == 0);
}

TEST_CASE("json: a file is written whole, and read again")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "sub" / "a.json"};
    CHECK(model::read_json(file).error() == model::JsonError::missing_file);
    REQUIRE(model::write_json(file, {{"name", "B\xc3\xb6"}}));
    REQUIRE(model::write_json(file, {{"name", "Ship"}})); // replaces it
    const auto json{model::read_json(file)};
    REQUIRE(json.has_value());
    CHECK((*json)["name"] == "Ship");
    CHECK_FALSE(std::filesystem::exists(file.parent_path() / "a.json.tmp"));
    // The parent is a file: it can't be written.
    CHECK(model::write_json(file / "b.json", {}).error() == model::JsonError::cannot_write);
    write_text(file, "{\"name\": ");
    CHECK(model::read_json(file).error() == model::JsonError::bad_format);
    write_text(file, "");
    CHECK(model::read_json(file).error() == model::JsonError::bad_format);
}

TEST_CASE("settings: they come back, and a broken file is kept and replaced by the defaults")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "settings.json"};
    CHECK(model::load_settings(file) == model::EditorSettings{});
    const model::EditorSettings settings{.closed_panels = {"Log"}, .fly_speed = 12.5f};
    model::save_settings(file, settings);
    CHECK(model::load_settings(file) == settings);

    write_text(file, R"({"closed_panels": ["Log", 3, null], "fly_speed": "fast", "other": 1})");
    CHECK(model::load_settings(file) == model::EditorSettings{.closed_panels = {"Log"}});
    write_text(file, R"({"fly_speed": -3})");
    CHECK(model::load_settings(file).fly_speed == model::EditorCamera::min_fly_speed);

    for (const std::string_view broken : {"{\"fly", "[1, 2]"})
    {
        write_text(file, broken);
        CHECK(model::load_settings(file) == model::EditorSettings{});
        CHECK_FALSE(std::filesystem::exists(file));
        CHECK(std::filesystem::exists(folder.path() / "settings.json.bad"));
    }
}

TEST_CASE("project: it comes back from its file, and other files are refused")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "Ship.primal"};
    CHECK(model::load_project(file).error() == model::FileError::missing_file);
    REQUIRE(model::save_project({.name = "Ship \xc3\xa4", .file = file}));
    const auto project{model::load_project(file)};
    REQUIRE(project.has_value());
    CHECK(project->name == "Ship \xc3\xa4");
    CHECK(project->file == file);

    using enum model::FileError;
    const std::pair<std::string_view, model::FileError> refused[]{
        {"<Game Name=\"Old\"/>", old_project},
        {"[]", wrong_format},
        {"{}", wrong_format},
        {R"({"format": 1, "version": 1, "name": "A"})", wrong_format},
        {R"({"format": "primal-project", "name": "A"})", wrong_format},
        {R"({"format": "primal-project", "version": "1", "name": "A"})", wrong_format},
        {R"({"format": "primal-project", "version": 0, "name": "A"})", wrong_format},
        {R"({"format": "primal-project", "version": 1, "name": ""})", bad_data},
        {R"({"format": "primal-project", "version": 2, "name": "A"})", newer_version},
    };
    for (const auto &[text, error] : refused)
    {
        CAPTURE(text);
        write_text(file, text);
        const auto result{model::load_project(file)};
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error() == error);
        CHECK_FALSE(model::to_message(error).empty());
    }
}

TEST_CASE("new project: names are checked by the rules of every system")
{
    const TestFolder folder{};
    using enum model::NewProjectError;
    const std::pair<std::string_view, model::NewProjectError> refused[]{
        {"", empty_name},
        {" \t", empty_name},
        {"a/b", forbidden_character},
        {"a\\b", forbidden_character},
        {"what?", forbidden_character},
        {"a\nb", forbidden_character},
        {"..", trailing_dot},
        {"Ship.", trailing_dot},
        {"CON", reserved_name},
        {"nul.txt", reserved_name},
        {"Com1", reserved_name},
        {"lpt9 .x", reserved_name},
    };
    for (const auto &[name, error] : refused)
    {
        CAPTURE(name);
        const auto result{model::check_new_project(name, folder.path())};
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error() == error);
        CHECK_FALSE(model::to_message(error).empty());
    }
    for (const std::string_view name :
         {"Ship", " Ship ", "Console", "COM0", "com10", "v1.2", "\xe3\x83\x95\xe3\x82\xa9"})
    {
        CAPTURE(name);
        CHECK(model::check_new_project(name, folder.path()).has_value());
    }
    CHECK(model::check_new_project("Ship", "").error() == bad_location);
    CHECK(model::check_new_project("Ship", "games").error() == bad_location);

    std::filesystem::create_directory(folder.path() / "Ship");
    CHECK(model::check_new_project("Ship", folder.path()).has_value());
    write_text(folder.path() / "Ship" / "a.txt", "a");
    CHECK(model::check_new_project("Ship", folder.path()).error() == folder_not_empty);
    write_text(folder.path() / "File", ""); // an empty file isn't an empty folder
    CHECK(model::check_new_project("File", folder.path()).error() == folder_not_empty);
}

TEST_CASE("new project: the editor's templates make projects that open")
{
    const TestFolder folder{};
    const auto templates{model::read_templates(platform::executable_directory() / "ProjectTemplates")};
    REQUIRE(templates.size() == 4);
    CHECK(templates[0].name == "Empty Project");
    for (const model::ProjectTemplate &project_template : templates)
    {
        CAPTURE(project_template.name);
        CHECK(std::filesystem::exists(project_template.icon));
        const auto project{
            model::create_project(project_template, " My " + project_template.name, folder.path() / "new" / "folder")};
        REQUIRE(project.has_value());
        CHECK(project->name == "My " + project_template.name);
        const auto opened{model::load_project(project->file)};
        REQUIRE(opened.has_value());
        CHECK(opened->name == project->name);
        REQUIRE(opened->scenes.size() == 1);
        CHECK(opened->scenes[0].scene.name == "Main");
        CHECK_FALSE(opened->scenes[0].problem.has_value());
        const std::filesystem::path made{project->file.parent_path()};
        CHECK(std::filesystem::is_directory(made / "Content"));
        CHECK(std::filesystem::is_directory(made / "GameCode"));
        CHECK(std::filesystem::exists(made / model::project_data_folder / model::screenshot_name));
        CHECK(
            model::create_project(project_template, project->name, folder.path() / "new" / "folder").error() ==
            model::NewProjectError::folder_not_empty);
    }
}

TEST_CASE("new project: a failure leaves nothing behind")
{
    const TestFolder folder{};
    const model::ProjectTemplate project_template{.name = "T", .icon = {}, .screenshot = {}, .folders = {"a", "a/b"}};
    write_text(folder.path() / "file", "a");
    CHECK(
        model::create_project(project_template, "Ship", folder.path() / "file").error() ==
        model::NewProjectError::cannot_write);
    // A template folder can't be made where the project file's folder has a file: a broken template.
    const model::ProjectTemplate broken{.name = "B", .icon = {}, .screenshot = {}, .folders = {std::string(5000, 'x')}};
    CHECK(model::create_project(broken, "Ship", folder.path()).error() == model::NewProjectError::cannot_write);
    CHECK_FALSE(std::filesystem::exists(folder.path() / "Ship"));
    // Without a picture it is still a project.
    CHECK(model::create_project(project_template, "Ship", folder.path()).has_value());
}

TEST_CASE("templates: broken ones are left out")
{
    const TestFolder folder{};
    CHECK(model::read_templates(folder.path() / "none").empty());
    for (const auto &[name, text] : {
             std::pair{"a", R"({"name": "A", "folders": ["x", 1]})"},
             std::pair{"b", R"({"name": 1})"},
             std::pair{"c", "[]"},
             std::pair{"d", "{"},
         })
    {
        std::filesystem::create_directory(folder.path() / name);
        write_text(folder.path() / name / "template.json", text);
    }
    std::filesystem::create_directory(folder.path() / "e");
    const auto templates{model::read_templates(folder.path())};
    REQUIRE(templates.size() == 1);
    CHECK(templates[0].folders == std::vector<std::string>{"x"});
}

TEST_CASE("recent projects: newest first, each once, and missing ones stay")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "settings" / "recent.json"};
    const model::Project a{.name = "A", .file = folder.path() / "a" / "A.primal"};
    const model::Project b{.name = "B", .file = folder.path() / u8"\u30d5" / "B.primal"};
    CHECK(model::read_recent_projects(file)->empty());
    REQUIRE(model::add_recent_project(file, a));
    REQUIRE(model::add_recent_project(file, b));
    REQUIRE(model::add_recent_project(file, {.name = "A", .file = folder.path() / "x" / ".." / "a" / "A.primal"}));
    const auto recent{model::read_recent_projects(file)};
    REQUIRE(recent.has_value());
    REQUIRE(recent->size() == 2);
    CHECK((*recent)[0].file == a.file);
    CHECK((*recent)[1].file == b.file);
    CHECK((*recent)[0].date.size() == 10);
}

TEST_CASE("recent projects: a broken list is kept beside the new one")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "recent.json"};
    const std::filesystem::path kept{folder.path() / "recent.json.bad"};
    const model::Project project{.name = "A", .file = folder.path() / "A.primal"};
    for (const std::string_view broken : {R"({"projects": [{"name": "Lost")", "[]", R"({"projects": 1})"})
    {
        CAPTURE(broken);
        write_text(file, broken);
        REQUIRE(model::add_recent_project(file, project));
        CHECK(model::read_recent_projects(file)->size() == 1);
        std::ifstream stream{kept, std::ios::binary};
        const std::string text{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
        CHECK(text == broken);
    }
    write_text(file, R"({"projects": [1, {"name": "A"}, {"name": 2, "file": "b"}, {"name": "C", "file": "c"}]})");
    const auto recent{model::read_recent_projects(file)};
    REQUIRE(recent.has_value());
    REQUIRE(recent->size() == 1);
    CHECK(recent->front().name == "C");
}

TEST_CASE("project actions: unsaved changes are asked about, and nothing is lost on the way")
{
    const TestFolder folder{};
    const std::filesystem::path first{folder.path() / "First.primal"};
    const std::filesystem::path second{folder.path() / "Second.primal"};
    REQUIRE(model::save_project({.name = "First", .file = first}));
    REQUIRE(model::save_project({.name = "Second", .file = second}));
    model::EditorState state{};
    state.recent_projects_file = folder.path() / "recent.json";
    using enum model::ProjectAction::Type;
    const model::ProjectAction open_second{.type = open, .file = second};

    CHECK(model::window_caption(state) == "Primal Editor");
    model::request(state, {.type = open, .file = first});
    REQUIRE(state.project.has_value());
    CHECK_FALSE(state.browser.is_shown);
    CHECK(model::window_caption(state) == "First - Primal Editor");

    state.project = model::Project{.name = "Changed", .file = first};
    REQUIRE(model::add_scene(state, "Cave").has_value());
    CHECK(model::window_caption(state) == "Changed* - Primal Editor");
    model::request(state, open_second);
    CHECK(open_name(state) == "Changed"); // waits
    model::resolve_prompt(state, model::PromptChoice::cancel);
    CHECK_FALSE(state.prompt.has_value());
    CHECK(model::is_modified(state));

    // It can't be saved: the prompt stays, and so does the project.
    state.project = model::Project{.name = "Changed", .file = first / "x.primal"};
    model::request(state, open_second);
    model::resolve_prompt(state, model::PromptChoice::save);
    CHECK(state.prompt.has_value());
    CHECK(open_name(state) == "Changed");
    CHECK_FALSE(state.problem.empty());

    state.project = model::Project{.name = "Changed", .file = first};
    model::resolve_prompt(state, model::PromptChoice::save);
    CHECK(open_name(state) == "Second");
    CHECK_FALSE(model::is_modified(state));
    CHECK(model::load_project(first)->name == "Changed");

    // Exit takes the prompt over; another request doesn't.
    REQUIRE(model::add_scene(state, "Cave").has_value());
    model::request(state, {.type = open, .file = first});
    model::request(state, {.type = exit});
    model::request(state, {.type = open, .file = first});
    REQUIRE(state.prompt.has_value());
    CHECK(state.prompt.value_or(open_second).type == exit);
    CHECK_FALSE(state.is_exit_wanted);
    model::resolve_prompt(state, model::PromptChoice::discard);
    CHECK(state.is_exit_wanted);

    // A project that can't be opened leaves the open one, and the browser says why.
    REQUIRE(model::undo(state));
    state.chosen_project = folder.path() / "gone.primal";
    model::handle_dialog_results(state);
    CHECK(open_name(state) == "Second");
    CHECK(state.browser.is_shown);
    CHECK_FALSE(state.problem.empty());
    CHECK_FALSE(state.chosen_project.has_value());
}

TEST_CASE("project actions: a file dialog starts in a folder that is there")
{
    const TestFolder folder{};
    CHECK(model::existing_folder(folder.path()) == folder.path());
    CHECK(model::existing_folder(folder.path() / "a" / "b") == folder.path());
    CHECK(model::existing_folder("").empty());
}

TEST_CASE("path text: UTF-8 both ways")
{
    const std::string text{"/tmp/\xe3\x83\x95\xc3\xbc/a b"};
    CHECK(model::path_from_utf8(text).generic_u8string() == std::u8string{text.begin(), text.end()});
    CHECK(model::path_from_utf8(model::to_utf8(model::path_from_utf8(text))) == model::path_from_utf8(text));
}

TEST_CASE("frame stats: the average of the last half second")
{
    model::FrameStats stats;
    CHECK(stats.milliseconds() == 0.f);
    CHECK(stats.text().empty());
    const auto add{[&](const u32 count, const f32 seconds)
                   {
                       for (u32 i{0}; i < count; ++i)
                       {
                           stats.add(seconds);
                       }
                   }};
    add(3, 0.02f);
    CHECK(stats.milliseconds() == doctest::Approx(20.f));
    add(60, 1.f / 60.f);
    CHECK(stats.milliseconds() == doctest::Approx(16.667f).epsilon(0.001));
    CHECK(stats.text() == "16.7 ms  60 FPS");
    add(8, 1.f / 30.f);
    CHECK(stats.milliseconds() > 17.f);
    CHECK(stats.milliseconds() < 33.f);
    add(8, 1.f / 30.f);
    CHECK(stats.text() == "33.3 ms  30 FPS");
    // A file dialog held the editor: that is over after half a second.
    stats.add(60.f);
    CHECK(stats.milliseconds() == doctest::Approx(60'000.f));
    add(31, 1.f / 60.f);
    CHECK(stats.text() == "16.7 ms  60 FPS");
    stats.add(0.f); // two frames in one tick of the clock
    CHECK(stats.milliseconds() > 0.f);
}

TEST_SUITE_END();
