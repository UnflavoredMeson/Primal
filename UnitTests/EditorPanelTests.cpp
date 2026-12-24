// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Canvas.h"
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "ImGuiBackend.h"
#include "Layout.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/PathText.h"
#include "Model/ProjectActions.h"
#include "Panels/EditorUi.h"
#include "Panels/Registry.h"
#include "Panels/Viewport.h"
#include "Platform/Platform.h"
#include "PngFile.h"
#include "UiTestEngine.h"

#include <IconsLucide.h>
#include <doctest.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_te_context.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using namespace primal;

// The editor's window without a window or a renderer: every panel drawn, and used as a user would.

namespace
{

namespace model = editor::model;
namespace panels = editor::panels;
namespace ui = editor::ui;

// The editor's UI at its first start.
struct Editor
{
    Editor()
    {
        panels::clear_registry();
        panels::register_editor_panels();
        state.is_layout_reset_wanted = true;
        state.browser.is_shown = false; // the tests of the browser show it
        state.log.update();
        state.log.clear(); // what other tests logged
    }
    ~Editor()
    {
        panels::clear_registry();
    }
    Editor(const Editor &) = delete;
    auto operator=(const Editor &) -> Editor & = delete;
    Editor(Editor &&) = delete;
    auto operator=(Editor &&) -> Editor & = delete;

    [[nodiscard]] auto run(const std::string_view name, std::function<void(ImGuiTestContext *)> test) -> bool
    {
        return session.run(name, std::move(test), [this] { panels::draw_editor_ui(state); });
    }

    [[nodiscard]] auto open_name() const -> std::string
    {
        return state.project ? state.project->name : std::string{};
    }

    ui_test::Session session;
    model::EditorState state{};
};

// A folder of its own for one test.
class ProjectFolder
{
  public:
    ProjectFolder()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
        std::filesystem::create_directories(_path);
    }
    ~ProjectFolder()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
    }
    ProjectFolder(const ProjectFolder &) = delete;
    auto operator=(const ProjectFolder &) -> ProjectFolder & = delete;
    ProjectFolder(ProjectFolder &&) = delete;
    auto operator=(ProjectFolder &&) -> ProjectFolder & = delete;

    [[nodiscard]] auto path() const -> const std::filesystem::path &
    {
        return _path;
    }

  private:
    std::filesystem::path _path{std::filesystem::temp_directory_path() / "primal-editor-panels"};
};

auto window(const char *const id) -> ImGuiWindow *
{
    ImGuiWindow *const found{ImGui::FindWindowByName((std::string{"###"} + id).c_str())};
    REQUIRE(found != nullptr);
    return found;
}

auto panel_index(const std::string_view title) -> u32
{
    const auto all{panels::registered_panels()};
    for (u32 i{0}; i < all.size(); ++i)
    {
        if (all[i].title == title)
        {
            return i;
        }
    }
    FAIL("no such panel");
    return 0;
}

auto draw_nothing(model::EditorState &) -> void
{
}

}

TEST_SUITE_BEGIN("editor_panels");

TEST_CASE("registry: titles are unique, menus keep their order")
{
    panels::clear_registry();
    panels::register_panel({.title = "A", .icon = "", .draw = &draw_nothing});
    panels::register_panel({.title = "A", .icon = "", .draw = &draw_nothing});
    panels::register_panel({.title = "B", .icon = "", .draw = &draw_nothing, .is_open_by_default = false});
    CHECK(panels::registered_panels().size() == 2);
    CHECK(panels::closed_panels() == std::vector<std::string>{"B"});
    panels::close_panels(std::vector<std::string>{"A", "gone"});
    CHECK(panels::closed_panels() == std::vector<std::string>{"A", "B"});
    CHECK_FALSE(panels::is_panel_open(99));

    panels::register_menu_item({.path = "File/Open", .run = &draw_nothing});
    panels::register_menu_item({.path = "Edit/Undo", .run = &draw_nothing});
    panels::register_menu_item({.path = "File/Exit", .run = &draw_nothing});
    panels::register_menu_item({.path = "NoMenu", .run = &draw_nothing});
    CHECK(panels::menus() == std::vector<std::string_view>{"File", "Edit"});
    const auto items{panels::menu_items_of("File")};
    REQUIRE(items.size() == 2);
    CHECK(panels::item_name(items[1]) == "Exit");
    panels::clear_registry();
    CHECK(panels::registered_panels().empty());
}

TEST_CASE("editor: the first start docks the viewport above the log")
{
    Editor editor{};
    CHECK(editor.run("start", [](ImGuiTestContext *const context) { context->Yield(3); }));
    const ImGuiWindow *const viewport{window("Viewport")};
    const ImGuiWindow *const log_window{window("Log")};
    REQUIRE(viewport->DockIsActive);
    REQUIRE(log_window->DockIsActive);
    CHECK(viewport->Pos.y + viewport->Size.y <= log_window->Pos.y);
    CHECK(viewport->Size.y > log_window->Size.y);
    CHECK(editor.state.viewport.is_visible);
    CHECK(editor.state.viewport.wanted_size.x == static_cast<u32>(viewport->Size.x));
}

TEST_CASE("editor: a floating panel stays where it is, and Reset Layout docks and opens everything")
{
    Editor editor{};
    CHECK(editor.run(
        "float",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->UndockWindow("//###Log");
            context->UndockWindow("//###Viewport");
            context->Yield(5);
        }));
    CHECK_FALSE(window("Log")->DockIsActive);
    CHECK_FALSE(window("Viewport")->DockIsActive);
    panels::set_panel_open(panel_index("Viewport"), false);
    CHECK(editor.run(
        "reset",
        [](ImGuiTestContext *const context)
        {
            context->MenuClick("//##MainMenuBar/View/Reset Layout");
            context->Yield(3);
        }));
    CHECK(window("Log")->DockIsActive);
    CHECK(window("Viewport")->DockIsActive);
    CHECK(panels::closed_panels().empty());
}

TEST_CASE("editor: closing the viewport stops its rendering, the View menu brings it back")
{
    Editor editor{};
    CHECK(editor.run(
        "close",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->MenuClick("//##MainMenuBar/View/Viewport");
            context->Yield(2);
        }));
    CHECK_FALSE(editor.state.viewport.is_visible);
    CHECK_FALSE(panels::is_panel_open(panel_index("Viewport")));
    CHECK(editor.run(
        "open",
        [](ImGuiTestContext *const context)
        {
            context->MenuClick("//##MainMenuBar/View/Viewport");
            context->Yield(2);
        }));
    CHECK(editor.state.viewport.is_visible);
    CHECK(editor.run("exit", [](ImGuiTestContext *const context) { context->MenuClick("//##MainMenuBar/File/Exit"); }));
    CHECK(editor.state.is_exit_wanted);
}

TEST_CASE("log panel: filters, search and Clear")
{
    Editor editor{};
    log::info(log::Category::editor, "apple");
    log::warning(log::Category::content, "pear");
    CHECK(editor.run(
        "filters",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->SetRef("//###Log");
            context->ItemClick("**/" ICON_LC_INFO "##info");
            context->ItemInputValue("##search", "PEA");
            context->ItemClick("##categories");
            context->ItemClick("//$FOCUSED/core");
            context->PopupCloseAll();
        }));
    CHECK_FALSE(editor.state.log_filter.levels[1]);
    CHECK(editor.state.log_filter.text == "PEA");
    CHECK_FALSE(editor.state.log_filter.categories[0]);
    CHECK(editor.state.log.rows(editor.state.log_filter).size() == 1);
    CHECK(editor.run(
        "clear",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("//###Log");
            context->ItemClick("**/" ICON_LC_TRASH_2 "##clear");
        }));
    CHECK(editor.state.log.messages().empty());
}

TEST_CASE("log panel: follows new messages until the user scrolls up")
{
    Editor editor{};
    const auto fill{[]
                    {
                        for (u32 i{0}; i < 200; ++i)
                        {
                            log::info(log::Category::test, "message {}", i);
                        }
                    }};
    const auto list{
        [] -> const ImGuiWindow *
        {
            for (const ImGuiWindow *const w : ImGui::GetCurrentContext()->Windows)
            {
                if (std::string_view{w->Name}.contains("##messages"))
                {
                    return w;
                }
            }
            return nullptr;
        }};
    fill();
    CHECK(editor.run("fill", [](ImGuiTestContext *const context) { context->Yield(5); }));
    REQUIRE(list() != nullptr);
    CHECK(list()->ScrollMax.y > 0.f);
    CHECK(list()->Scroll.y == doctest::Approx(list()->ScrollMax.y));
    fill();
    CHECK(editor.run("more", [](ImGuiTestContext *const context) { context->Yield(5); }));
    CHECK(editor.state.log_follows_end);
    CHECK(list()->Scroll.y == doctest::Approx(list()->ScrollMax.y));

    CHECK(editor.run(
        "scroll up",
        [&](ImGuiTestContext *const context)
        {
            context->MouseMoveToPos(list()->Rect().GetCenter());
            context->MouseWheelY(5.f);
            context->Yield(5);
        }));
    CHECK_FALSE(editor.state.log_follows_end);
    const f32 scroll{list()->Scroll.y};
    CHECK(scroll < list()->ScrollMax.y);
    fill();
    CHECK(editor.run("stays", [](ImGuiTestContext *const context) { context->Yield(5); }));
    CHECK(list()->Scroll.y == doctest::Approx(scroll));

    CHECK(editor.run(
        "follow",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("//###Log");
            context->ItemClick("**/" ICON_LC_ARROW_DOWN_TO_LINE "##follow");
            context->Yield(5);
        }));
    CHECK(editor.state.log_follows_end);
    CHECK(list()->Scroll.y == doctest::Approx(list()->ScrollMax.y));
}

TEST_CASE("viewport panel: the mouse and the keys move the camera, and a drag doesn't move the panel")
{
    Editor editor{};
    const model::EditorCamera start{};
    CHECK(editor.run(
        "orbit",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->SetRef("//###Viewport");
            context->ItemDragWithDelta("##viewport", {50.f, 0.f});
        }));
    CHECK(editor.state.camera.yaw == start.yaw); // a plain left drag is for selecting, later
    CHECK(window("Viewport")->DockIsActive);
    CHECK(editor.run(
        "middle drag",
        [](ImGuiTestContext *const context)
        {
            context->MouseMove("//###Viewport/##viewport");
            context->MouseDown(ImGuiMouseButton_Middle);
            context->MouseMoveToPos({ImGui::GetMousePos().x + 60.f, ImGui::GetMousePos().y});
            context->MouseUp(ImGuiMouseButton_Middle);
        }));
    CHECK(editor.state.camera.yaw < start.yaw);
    CHECK(editor.state.camera.focus.x == doctest::Approx(start.focus.x));

    const math::v3 eye{editor.state.camera.position()};
    CHECK(editor.run(
        "fly",
        [](ImGuiTestContext *const context)
        {
            context->MouseMove("//###Viewport/##viewport");
            context->KeyDown(ImGuiKey_W); // without the right button W does nothing
            context->Yield(3);
            context->KeyUp(ImGuiKey_W);
        }));
    CHECK(editor.state.camera.position().z == doctest::Approx(eye.z));
    CHECK(editor.run(
        "fly",
        [](ImGuiTestContext *const context)
        {
            context->MouseMove("//###Viewport/##viewport");
            context->MouseDown(ImGuiMouseButton_Right);
            context->KeyDown(ImGuiKey_W);
            context->Yield(10);
            context->KeyUp(ImGuiKey_W);
            context->MouseUp(ImGuiMouseButton_Right);
            context->MouseWheelY(1.f);
            context->Yield(2);
        }));
    CHECK(editor.state.camera.position().z > eye.z);
    CHECK(editor.state.camera.distance < start.distance);
}

TEST_CASE("viewport: the grid is drawn and a view without a size has none")
{
    const ui_test::Session session{};
    const model::EditorCamera camera{};
    CHECK(panels::viewport_lines(camera, {.x = 800.f, .y = 600.f}).size() > 100);
    CHECK(panels::viewport_lines(camera, {}).empty());
}

TEST_CASE("project browser: makes a project from a template and opens it")
{
    Editor editor{};
    const ProjectFolder folder{};
    editor.state.browser.is_shown = true;
    editor.state.recent_projects_file = folder.path() / "recent.json";
    editor.state.templates_folder = platform::executable_directory() / "ProjectTemplates";
    editor.state.browser.new_location = model::to_utf8(folder.path());
    CHECK(editor.run(
        "bad name",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("//Projects");
            context->ItemClick(ICON_LC_FILE_PLUS " New Project");
            context->ItemClick("**/template 2/##row");
            context->ItemInputValue("**/##name", "NUL");
            context->ItemClick("**/" ICON_LC_FILE_PLUS " Create"); // disabled
        }));
    CHECK(editor.state.browser.new_problem == model::NewProjectError::reserved_name);
    CHECK_FALSE(editor.state.project.has_value());
    CHECK(editor.run(
        "create",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("//Projects");
            context->ItemInputValue("**/##name", "Ship");
            context->ItemClick("**/" ICON_LC_FILE_PLUS " Create");
            context->Yield(3);
        }));
    REQUIRE(editor.state.project.has_value());
    CHECK(editor.open_name() == "Ship");
    CHECK(editor.state.browser.selected_template == 2);
    CHECK(std::filesystem::exists(folder.path() / "Ship" / "Ship.primal"));
    CHECK_FALSE(editor.state.browser.is_shown);
    // The editor behind it can be used again.
    CHECK(editor.run(
        "menu", [](ImGuiTestContext *const context) { context->MenuClick("//##MainMenuBar/View/Viewport"); }));
    CHECK_FALSE(panels::is_panel_open(panel_index("Viewport")));
}

TEST_CASE("project browser: opens a recent project, and a missing one can't be opened")
{
    Editor editor{};
    const ProjectFolder folder{};
    editor.state.recent_projects_file = folder.path() / "recent.json";
    const model::Project ship{.name = "Ship", .file = folder.path() / "Ship.primal"};
    REQUIRE(model::save_project(ship));
    REQUIRE(model::add_recent_project(editor.state.recent_projects_file, ship));
    REQUIRE(
        model::add_recent_project(
            editor.state.recent_projects_file, {.name = "Gone", .file = folder.path() / "Gone.primal"}));
    CHECK(editor.run(
        "missing",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            context->MenuClick("//##MainMenuBar/File/Open Project...");
            context->Yield(2);
            context->SetRef("//Projects");
            context->ItemDoubleClick("**/recent 0/##row");
        }));
    CHECK_FALSE(editor.state.project.has_value());
    CHECK(editor.state.browser.is_shown);
    CHECK(editor.run(
        "open",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("//Projects");
            context->ItemClick("**/recent 1/##row");
            context->ItemClick(ICON_LC_FOLDER_OPEN " Open");
            context->Yield(2);
        }));
    REQUIRE(editor.state.project.has_value());
    CHECK(editor.open_name() == "Ship");
    CHECK_FALSE(editor.state.browser.is_shown);
}

TEST_CASE("unsaved changes: the prompt shows alone and over the browser")
{
    Editor editor{};
    const ProjectFolder folder{};
    editor.state.recent_projects_file = folder.path() / "recent.json";
    const model::Project ship{.name = "Ship", .file = folder.path() / "Ship.primal"};
    const model::Project boat{.name = "Boat", .file = folder.path() / "Boat.primal"};
    REQUIRE(model::save_project(ship));
    REQUIRE(model::save_project(boat));
    REQUIRE(model::add_recent_project(editor.state.recent_projects_file, boat));
    model::request(editor.state, {.type = model::ProjectAction::Type::open, .file = ship.file});
    REQUIRE(model::add_scene(editor.state, "Cave").has_value());
    CHECK(editor.run(
        "exit, cancel",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            context->MenuClick("//##MainMenuBar/File/Exit");
            context->Yield(2);
            context->ItemClick("//Unsaved changes/Cancel");
            context->Yield(2);
        }));
    CHECK_FALSE(editor.state.is_exit_wanted);
    CHECK_FALSE(editor.state.prompt.has_value());
    CHECK(editor.run(
        "open another, don't save",
        [](ImGuiTestContext *const context)
        {
            context->MenuClick("//##MainMenuBar/File/Open Project...");
            context->Yield(2);
            context->ItemDoubleClick("//Projects/**/recent 1/##row");
            context->Yield(2);
            context->ItemClick("//Unsaved changes/Don't Save");
            context->Yield(3);
        }));
    CHECK(editor.open_name() == "Boat");
    CHECK_FALSE(editor.state.browser.is_shown);
    REQUIRE(model::add_scene(editor.state, "Cave").has_value());
    CHECK(editor.run(
        "exit, save",
        [](ImGuiTestContext *const context)
        {
            context->MenuClick("//##MainMenuBar/File/Exit");
            context->Yield(2);
            context->ItemClick("//Unsaved changes/Save");
            context->Yield(2);
        }));
    CHECK(editor.state.is_exit_wanted);
    CHECK_FALSE(model::is_modified(editor.state));
}

TEST_CASE("pictures: a PNG file is read, and a broken one is refused")
{
    const ui::Pixels icon{
        ui::load_png(platform::executable_directory() / "ProjectTemplates" / "EmptyProject" / "Icon.png").value_or({})};
    CHECK(icon.width == 32);
    CHECK(icon.height == 32);
    REQUIRE(icon.rgba.size() == 32 * 32 * 4);
    CHECK(icon.rgba.back() == 0xff);
    const ProjectFolder folder{};
    CHECK_FALSE(ui::load_png(folder.path() / "none.png").has_value());
    std::ofstream{folder.path() / "broken.png", std::ios::binary} << "\x89PNG\r\n\x1a\n";
    CHECK_FALSE(ui::load_png(folder.path() / "broken.png").has_value());
}

TEST_CASE("canvas: a surface's picture becomes a command with its id")
{
    REQUIRE(ui::imgui_backend::initialize({.window = {}, .create_textures = false}));
    ui::imgui_backend::set_display_size_for_tests(800.f, 600.f, 1.f);
    const graphics::Surface surface{graphics::SurfaceId{7}};
    u32 surface_commands{0};
    for (u32 frame{0}; frame < 3; ++frame)
    {
        surface_commands = 0;
        ui::imgui_backend::new_frame(1.f / 60.f);
        bool is_open{true};
        if (ui::begin_panel("Picture", "picture", is_open, true))
        {
            static_cast<void>(ui::canvas("##canvas", surface, {.x = 20.f, .y = 20.f}, {}));
            static_cast<void>(ui::canvas("##none", {}, {.x = 20.f, .y = 20.f}, {}));
        }
        ui::end_panel();
        for (const graphics::UiDrawList &list : ui::imgui_backend::render().lists)
        {
            for (const graphics::UiDrawCommand &command : list.commands)
            {
                if (id::is_valid(command.surface_id))
                {
                    ++surface_commands;
                    CHECK(command.surface_id == 7);
                    CHECK_FALSE(id::is_valid(command.texture_id));
                }
            }
        }
    }
    CHECK(surface_commands == 1);
    ui::imgui_backend::shutdown();
}

TEST_SUITE_END();
