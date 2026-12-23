// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "Model/EditorCamera.h"
#include "Model/EditorSettings.h"
#include "Model/EditorState.h"
#include "Model/JsonFile.h"
#include "Model/LogView.h"
#include "Model/PathText.h"
#include "Model/ViewMath.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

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

// A folder of its own for one test, whose name the system code page can't hold.
class TestFolder
{
  public:
    TestFolder()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
        std::filesystem::create_directories(_path);
    }
    ~TestFolder()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
    }
    TestFolder(const TestFolder &) = delete;
    auto operator=(const TestFolder &) -> TestFolder & = delete;
    TestFolder(TestFolder &&) = delete;
    auto operator=(TestFolder &&) -> TestFolder & = delete;

    [[nodiscard]] auto path() const -> const std::filesystem::path &
    {
        return _path;
    }

  private:
    std::filesystem::path _path{
        std::filesystem::temp_directory_path() / std::filesystem::path{u8"primal-editor-\u30d5\u30a9"}};
};

auto write_text(const std::filesystem::path &file, const std::string_view text) -> void
{
    std::ofstream{file, std::ios::binary} << text;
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
    CHECK(camera.pitch < math::half_pi);
    CHECK(camera.front().y > 0.99f);
    camera.orbit(0.f, -100.f);
    CHECK(camera.pitch > -math::half_pi);
}

TEST_CASE("camera: the rotation turns +Z to the front")
{
    using namespace math;
    model::EditorCamera camera{};
    camera.orbit(0.9f, 0.6f);
    check_near(to_v3(rotate3(load(v3{.x = 0.f, .y = 0.f, .z = 1.f}), load(camera.rotation()))), camera.front());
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
    REQUIRE(model::write_json(file, {{"name", "B\u00f6"}}));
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

TEST_CASE("path text: UTF-8 both ways")
{
    const std::string text{"/tmp/\xe3\x83\x95\xc3\xbc/a b"};
    CHECK(model::path_from_utf8(text).generic_u8string() == std::u8string{text.begin(), text.end()});
    CHECK(model::path_from_utf8(model::to_utf8(model::path_from_utf8(text))) == model::path_from_utf8(text));
}

TEST_SUITE_END();
