// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Canvas.h"
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "ImGuiBackend.h"
#include "Layout.h"
#include "Model/ClassFields.h"
#include "Model/ClassProbe.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/GizmoDrag.h"
#include "Model/Guid.h"
#include "Model/NewActor.h"
#include "Model/PathText.h"
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/PrefabInstances.h"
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

#include <algorithm>
#include <cstdlib>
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

TEST_CASE("editor: a layout file without a place for a new panel gets the default layout, once")
{
    Editor editor{};
    editor.state.is_layout_reset_wanted = false; // there is a file, and it knows none of the panels
    CHECK(editor.run("old file", [](ImGuiTestContext *const context) { context->Yield(3); }));
    CHECK(window("Outliner")->DockIsActive);
    CHECK(window("Details")->DockIsActive);
    CHECK(editor.run(
        "undock",
        [](ImGuiTestContext *const context)
        {
            context->UndockWindow("//###Details");
            context->Yield(3);
        }));
    editor.state.is_layout_checked = false; // the next start: every panel has a place
    CHECK(editor.run("start again", [](ImGuiTestContext *const context) { context->Yield(3); }));
    CHECK_FALSE(window("Details")->DockIsActive);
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
    CHECK(editor.state.camera.front().x == start.front().x); // a plain left drag is for selecting, later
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
    CHECK(editor.state.camera.front().x < start.front().x);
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

// An open project with a scene that has only its light, and the tree's rows by GUID.
auto open_scene(Editor &editor, const std::filesystem::path &file = "Ship.primal") -> model::Guid
{
    model::Scene scene{model::make_scene("Main")};
    const model::Guid light{scene.actors.at(0).guid};
    editor.state.project = model::Project{
        .name = "Ship", .file = file, .scenes = {{.path = "Scenes/Main.scene", .scene = std::move(scene)}}};
    return light;
}

auto active_scene(const Editor &editor) -> const model::Scene &
{
    static const model::Scene none{};
    const std::optional<model::Project> &project{editor.state.project};
    return project ? project->scenes.at(project->active_scene).scene : none;
}

auto tree_row(const model::Guid &guid) -> std::string
{
    return "//###Outliner/**/###" + to_text(guid);
}

auto details(const std::string_view item) -> std::string
{
    return "//###Details/**/" + std::string{item};
}

TEST_CASE("viewport: the grid is drawn and a view without a size has none")
{
    const ui_test::Session session{};
    const model::EditorState state{};
    CHECK(panels::viewport_lines(state, {.x = 800.f, .y = 600.f}).size() > 100);
    CHECK(panels::viewport_lines(state, {}).empty());
}

TEST_CASE("viewport: a drag of the gizmo moves what is selected, once in the undo list")
{
    Editor editor{};
    open_scene(editor);
    model::EditorState &state{editor.state};
    model::Actor made{model::make_actor_of_part("actor::MeshPart")};
    const model::Guid box{made.guid};
    REQUIRE(model::add_actor(state, std::move(made)).has_value());
    const auto transform{
        [&] -> model::Transform
        {
            const model::Actor *const actor{model::find_actor(active_scene(editor), box)};
            return actor != nullptr ? actor->parts.at(0).transform : model::Transform{};
        }};
    const model::EditorCamera camera_before{state.camera};
    // The gizmo's center is the middle of the picture, where the camera looks; its X handle points to the left, since
    // the camera looks along +Z.
    const auto drag{[](ImGuiTestContext *const context, const f32 by, const bool with_alt)
                    {
                        context->Yield(3);
                        const ImGuiTestItemInfo canvas{context->ItemInfo("//###Viewport/##viewport")};
                        const ImVec2 center{canvas.RectFull.GetCenter()};
                        context->MouseMoveToPos({center.x - 40.f, center.y});
                        if (with_alt)
                        {
                            context->KeyDown(ImGuiMod_Alt);
                        }
                        context->MouseDown(ImGuiMouseButton_Left);
                        context->Yield(2);
                        context->MouseMoveToPos({center.x - 40.f - by, center.y});
                        context->Yield(2);
                        context->MouseUp(ImGuiMouseButton_Left);
                        if (with_alt)
                        {
                            context->KeyUp(ImGuiMod_Alt);
                        }
                        context->Yield(2);
                    }};
    CHECK(editor.run("move", [&](ImGuiTestContext *const context) { drag(context, 60.f, false); }));
    const model::Transform moved{transform()};
    CHECK(moved.position.x > 0.2f);
    CHECK(moved.position.y == 0.f);
    CHECK(moved.position.z == 0.f);
    CHECK(state.camera.front().x == camera_before.front().x);
    CHECK_FALSE(state.gizmo.drag.has_value());
    REQUIRE(model::undo(state));
    CHECK(transform() == model::Transform{});

    CHECK(editor.run("alt orbits", [&](ImGuiTestContext *const context) { drag(context, 60.f, true); }));
    CHECK(transform() == model::Transform{});
    CHECK(state.camera.front().x != camera_before.front().x);
    state.camera = camera_before;

    CHECK(editor.run(
        "keys and buttons",
        [&](ImGuiTestContext *const context)
        {
            context->KeyPress(ImGuiKey_R);
            context->Yield(2);
            drag(context, 60.f, false);
        }));
    CHECK(state.gizmo.operation == model::GizmoOperation::scale);
    CHECK(transform().scale.x > 1.1f);
    CHECK(transform().scale.y == 1.f);
    CHECK(transform().position.x == 0.f);
    CHECK(editor.run(
        "toolbar",
        [](ImGuiTestContext *const context)
        {
            context->ItemClick("//###Viewport/" ICON_LC_ROTATE_3D "##rotate");
            context->ItemClick("//###Viewport/" ICON_LC_GLOBE "##world");
            context->Yield(2);
        }));
    CHECK(state.gizmo.operation == model::GizmoOperation::rotate);
    CHECK(state.gizmo.space == model::GizmoSpace::local);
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

TEST_CASE("outliner: Add Actor adds, selects and undoes")
{
    Editor editor{};
    open_scene(editor);
    editor.state.camera.focus = {.x = 1.f, .y = 2.f, .z = 3.f};
    CHECK(editor.run(
        "add",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemClick("//###Outliner/" ICON_LC_PLUS " Add Actor");
            context->Yield(2);
            context->ItemClick("//$FOCUSED/" ICON_LC_LIGHTBULB " Point Light");
            context->Yield(3);
        }));
    REQUIRE(active_scene(editor).actors.size() == 2);
    const model::Actor lamp{active_scene(editor).actors[1]};
    CHECK(lamp.name == "Point Light");
    CHECK(lamp.parts[0].class_name == "actor::PointLightPart");
    CHECK(lamp.parts[0].transform.position.y == 2.f);
    CHECK(editor.state.selection == model::select_actor(lamp.guid));
    CHECK(editor.run("undo", [](ImGuiTestContext *const context) { context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_Z); }));
    CHECK(active_scene(editor).actors.size() == 1);
    CHECK(editor.run(
        "redo, delete",
        [](ImGuiTestContext *const context)
        {
            context->MenuClick("//##MainMenuBar/Edit/###Redo");
            context->Yield(2);
            context->KeyPress(ImGuiKey_Delete);
            context->Yield(2);
        }));
    CHECK(active_scene(editor).actors.size() == 1);
    CHECK(editor.state.history.undo_label() == "Remove Actor");
}

TEST_CASE("outliner: renames with F2, and Escape leaves the name")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    const std::string old_name{active_scene(editor).actors[0].name};
    CHECK(editor.run(
        "escape",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemClick(tree_row(light).c_str());
            context->KeyPress(ImGuiKey_F2);
            context->Yield(3);
            context->KeyChars("Moon");
            context->KeyPress(ImGuiKey_Escape);
            context->Yield(3);
        }));
    CHECK(editor.state.selection == model::select_actor(light));
    CHECK(active_scene(editor).actors[0].name == old_name);
    CHECK_FALSE(editor.state.outliner.rename.has_value());
    CHECK(editor.run(
        "enter",
        [](ImGuiTestContext *const context)
        {
            context->KeyPress(ImGuiKey_F2);
            context->Yield(3);
            context->KeyChars("Sun");
            context->KeyPress(ImGuiKey_Enter);
            context->Yield(3);
        }));
    CHECK(active_scene(editor).actors[0].name == "Sun");
    CHECK_FALSE(editor.state.outliner.rename.has_value());
    CHECK(editor.run(
        "Delete edits the text, not the scene",
        [](ImGuiTestContext *const context)
        {
            context->KeyPress(ImGuiKey_F2);
            context->Yield(3);
            context->KeyPress(ImGuiKey_Delete);
            context->KeyChars("Star");
            context->KeyPress(ImGuiKey_Enter);
            context->Yield(3);
        }));
    REQUIRE(active_scene(editor).actors.size() == 1);
    CHECK(active_scene(editor).actors[0].name == "Star");
}

TEST_CASE("outliner: an actor dropped on another hangs on it, and dropped on the scene it is free again")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    const model::Guid flag{model::add_actor(editor.state, model::make_actor("actor::Actor")).value_or(model::Guid{})};
    CHECK(editor.run(
        "attach",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemDragAndDrop(tree_row(light).c_str(), tree_row(flag).c_str());
            context->Yield(3);
        }));
    const model::Actor *const attached{model::find_actor(active_scene(editor), light)};
    REQUIRE(attached != nullptr);
    CHECK(attached->attached_to == model::find_actor(active_scene(editor), flag)->parts[0].guid);
    // The other way round it would hang on itself: refused, and the user sees why.
    editor.state.selection = model::select_actor(light);
    CHECK(editor.run(
        "refused",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3); // the selected row is made visible in its new place
            context->ItemDragAndDrop(tree_row(flag).c_str(), tree_row(light).c_str());
            context->Yield(3);
        }));
    CHECK_FALSE(model::find_actor(active_scene(editor), flag)->attached_to.is_valid());
    CHECK(editor.state.problem == model::to_message(model::EditError::loop));
    CHECK(editor.run(
        "detach",
        [&](ImGuiTestContext *const context)
        {
            context->ItemDragAndDrop(tree_row(light).c_str(), "//###Outliner/**/###Scenes\\/Main.scene");
            context->Yield(3);
        }));
    CHECK_FALSE(model::find_actor(active_scene(editor), light)->attached_to.is_valid());
    CHECK(editor.state.problem.empty());
}

TEST_CASE("outliner: File/New Scene opens a scene and asks for its name")
{
    Editor editor{};
    open_scene(editor);
    CHECK(editor.run(
        "new scene",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->MenuClick("//##MainMenuBar/File/###New Scene");
            context->Yield(4);
            context->KeyChars("Cave");
            context->KeyPress(ImGuiKey_Enter);
            context->Yield(3);
        }));
    CHECK(editor.state.project.value_or(model::Project{}).scenes.size() == 2);
    CHECK(active_scene(editor).name == "Cave");
    CHECK(active_scene(editor).actors.size() == 1);
    CHECK(editor.run(
        "the first again",
        [](ImGuiTestContext *const context)
        {
            context->ItemDoubleClick("//###Outliner/**/###Scenes\\/Main.scene");
            context->Yield(2);
        }));
    CHECK(active_scene(editor).name == "Main");
}

TEST_CASE("details: a drag is one step, a reset is another")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    editor.state.selection = model::select_actor(light);
    const auto component{
        [&] -> const model::Component *
        {
            const model::Part &root{active_scene(editor).actors[0].parts[0]};
            return root.components.empty() ? nullptr : &root.components[0];
        }};
    CHECK(editor.run(
        "drag",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemDragWithDelta(details("##intensity").c_str(), {80.f, 0.f});
            context->Yield(2);
        }));
    REQUIRE(component() != nullptr);
    CHECK(component()->type == "render::DirectionalLight");
    CHECK(component()->fields.at(0).name == "intensity");
    CHECK(editor.state.history.undo_label() == "Set intensity");
    CHECK(editor.run(
        "type",
        [](ImGuiTestContext *const context)
        {
            context->ItemInputValue(details("##intensity").c_str(), 4.5f);
            context->Yield(2);
        }));
    CHECK(component()->fields.at(0).value == "4.5");
    CHECK(editor.run(
        "reset",
        [](ImGuiTestContext *const context)
        {
            context->ItemClick(details(ICON_LC_UNDO_2 "##reset").c_str());
            context->Yield(2);
        }));
    CHECK(component() == nullptr);
    REQUIRE(model::undo(editor.state));
    REQUIRE(model::undo(editor.state));
    REQUIRE(model::undo(editor.state));
    CHECK_FALSE(model::undo(editor.state));
}

TEST_CASE("details: a name that is still typed belongs to the object it was typed for, also on Ctrl+S")
{
    Editor editor{};
    const ProjectFolder folder{};
    const model::Guid light{open_scene(editor, folder.path() / "Ship.primal")};
    const model::Guid flag{model::add_actor(editor.state, model::make_actor("actor::Actor")).value_or(model::Guid{})};
    editor.state.selection = model::select_actor(light);
    CHECK(editor.run(
        "select another while typing",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemClick(details("##name").c_str());
            context->KeyCharsReplace("Sun");
            context->ItemClick(tree_row(flag).c_str());
            context->Yield(3);
        }));
    CHECK(editor.state.selection == model::select_actor(flag));
    CHECK(model::find_actor(active_scene(editor), light)->name == "Sun");
    CHECK(model::find_actor(active_scene(editor), flag)->name == "Actor");
    CHECK(editor.run(
        "save while typing",
        [](ImGuiTestContext *const context)
        {
            context->ItemClick(details("##name").c_str());
            context->KeyCharsReplace("Flag");
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_S);
            context->Yield(3);
        }));
    CHECK_FALSE(model::is_modified(editor.state));
    const auto saved{model::load_project(folder.path() / "Ship.primal")};
    REQUIRE(saved.has_value());
    REQUIRE(saved->scenes.size() == 1);
    CHECK(saved->scenes[0].scene == active_scene(editor));
    CHECK(model::find_actor(saved->scenes[0].scene, flag)->name == "Flag");
}

TEST_CASE("details: fields of a game class, with inherited ones, limits, whole 64-bit numbers and references")
{
    Editor editor{};
    open_scene(editor);
    model::EditorState &state{editor.state};
    const model::Guid crane{model::add_actor(state, model::make_actor("EditTestCrane")).value_or(model::Guid{})};
    const model::Guid tall{model::add_actor(state, model::make_actor("EditTestTallCrane")).value_or(model::Guid{})};
    const auto value{
        [&](const std::string_view name) -> std::string
        {
            const std::string *const found{
                model::find_value(model::find_actor(active_scene(editor), tall)->fields, name)};
            return found != nullptr ? *found : "none";
        }};
    CHECK(editor.run(
        "values",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemInputValue(details("##speed").c_str(), 99.f);
            context->ItemInputValue(details("##serial").c_str(), "18446744073709551614");
            context->ItemClick(details("##partner").c_str());
            context->Yield(2);
            context->ItemClick("//$FOCUSED/$$1/Edit Test Crane");
            context->Yield(2);
        }));
    CHECK(value("speed") == "10.0"); // its limit
    CHECK(value("serial") == R"("18446744073709551614")");
    CHECK(value("partner") == '"' + to_text(crane) + '"');
    CHECK(editor.run(
        "not a number",
        [](ImGuiTestContext *const context)
        {
            context->ItemInputValue(details("##serial").c_str(), "many");
            context->Yield(2);
        }));
    CHECK(value("serial") == R"("18446744073709551614")");
    CHECK_FALSE(state.problem.empty());
}

TEST_CASE("details: a whole number stays in its limits: the field's, or its type's")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    REQUIRE(model::add_behavior(editor.state, light, "EditTestSwing").has_value());
    editor.state.selection = model::select_behavior(light, 0);
    const auto type{
        [&](const char *const text) -> std::string
        {
            CHECK(editor.run(
                "type",
                [text](ImGuiTestContext *const context)
                {
                    context->Yield(3);
                    context->ItemInputValue(details("##steps").c_str(), text);
                    context->Yield(2);
                }));
            const std::vector<model::Field> &fields{active_scene(editor).actors.at(0).behaviors.at(0).fields};
            const std::string *const value{model::find_value(fields, "steps")};
            return value != nullptr ? *value : "none";
        }};
    CHECK(type("9000") == "500");
    CHECK(type("-3") == "0");
}

TEST_CASE("details: every selection and every class is drawn without a change")
{
    Editor editor{};
    open_scene(editor);
    model::EditorState &state{editor.state};
    REQUIRE(state.project.has_value());
    model::Actor unknown{model::make_actor("actor::Actor")};
    unknown.class_name = "game::Gone";
    unknown.fields = {{.name = "old", .value = "[1]"}};
    REQUIRE(model::add_actor(state, unknown).has_value());
    for (const std::string &name : model::part_classes())
    {
        REQUIRE(model::add_actor(state, model::make_actor_of_part(name)).has_value());
    }
    for (const std::string &name : model::component_types())
    {
        static_cast<void>(model::add_component(state, unknown.parts[0].guid, name).has_value());
    }
    for (const std::string &name : model::behavior_classes())
    {
        REQUIRE(model::add_behavior(state, unknown.guid, name).has_value());
    }
    std::vector<model::Selection> selections{{}, model::select_scene("Scenes/Main.scene")};
    for (const model::Actor &actor : active_scene(editor).actors)
    {
        selections.push_back(model::select_actor(actor.guid));
        for (const model::Part &part : actor.parts)
        {
            selections.push_back(model::select_part(actor.guid, part.guid));
        }
    }
    selections.push_back(model::select_behavior(unknown.guid, 0));
    const u64 version_before{state.history.version()};
    for (const model::Selection &selection : selections)
    {
        state.selection = selection;
        REQUIRE(editor.run("draw", [](ImGuiTestContext *const context) { context->Yield(2); }));
        CHECK(state.selection == selection);
    }
    CHECK(state.history.version() == version_before);
}

// A crane in the scene that is an instance of its own prefab, "Edit Test Crane", with a Swing.
struct PrefabEditor : Editor
{
    PrefabEditor()
    {
        open_scene(*this, folder.path() / "Ship.primal");
        crane = model::add_actor(state, model::make_actor("EditTestCrane")).value_or(model::Guid{});
        REQUIRE(model::add_behavior(state, crane, "EditTestSwing").has_value());
        REQUIRE(model::set_field(state, {.object = crane}, "speed", "4.0").has_value());
        model::end_merge(state);
        state.selection = model::select_actor(crane);
    }
    auto save_as_prefab() -> void
    {
        prefab = model::save_as_prefab(state, crane).value_or(model::Guid{});
        REQUIRE(prefab.is_valid());
    }
    [[nodiscard]] auto prefabs() const -> const std::vector<model::Prefab> &
    {
        REQUIRE(state.project.has_value());
        return state.project->prefabs; // NOLINT(bugprone-unchecked-optional-access): required above
    }
    [[nodiscard]] auto speed_of(const model::Guid &guid) const -> std::string
    {
        const model::Actor *const actor{model::find_actor(active_scene(*this), guid)};
        REQUIRE(actor != nullptr);
        const std::string *const value{model::find_value(actor->fields, "speed")};
        return value != nullptr ? *value : "none";
    }
    auto click(const std::string &item) -> void
    {
        CHECK(
            run("click",
                [&](ImGuiTestContext *const context)
                {
                    context->Yield(3);
                    context->ItemClick(item.c_str());
                    context->Yield(3);
                }));
    }

    ProjectFolder folder;
    model::Guid crane;
    model::Guid prefab;
};

constexpr const char *save_prefab_button{"//###Viewport/" ICON_LC_SAVE " Save Prefab"};
constexpr const char *close_prefab_button{"//###Viewport/" ICON_LC_X " Close"};

TEST_CASE("prefabs: made from an actor, placed, changed on one copy, and edited for all")
{
    PrefabEditor editor{};
    model::EditorState &state{editor.state};
    editor.click(details(ICON_LC_PACKAGE " Save as Prefab"));
    REQUIRE(editor.prefabs().size() == 1);
    CHECK(model::find_actor(active_scene(editor), editor.crane)->prefab == editor.prefabs()[0].guid);

    state.camera.focus = {.x = 3.f};
    CHECK(editor.run(
        "place",
        [](ImGuiTestContext *const context)
        {
            context->ItemClick("//###Outliner/" ICON_LC_PLUS " Add Actor");
            context->Yield(2);
            context->MenuClick("//$FOCUSED/" ICON_LC_PACKAGE " Prefabs/Edit Test Crane");
            context->Yield(3);
        }));
    REQUIRE(active_scene(editor).actors.size() == 3);
    const model::Guid copy{active_scene(editor).actors[2].guid};
    CHECK(state.selection == model::select_actor(copy));
    CHECK(active_scene(editor).actors[2].parts[0].transform.position.x == 3.f);
    CHECK(editor.run(
        "change the copy",
        [](ImGuiTestContext *const context)
        {
            context->ItemInputValue(details("##speed").c_str(), 9.f);
            context->Yield(2);
        }));
    CHECK(editor.speed_of(copy) == "9.0");

    editor.click(details(ICON_LC_PACKAGE_OPEN " Edit Prefab"));
    REQUIRE(model::opened_prefab(state) != nullptr);
    CHECK(editor.run(
        "edit the prefab",
        [](ImGuiTestContext *const context)
        {
            context->ItemInputValue(details("##speed").c_str(), 1.f);
            context->Yield(2);
        }));
    editor.click(save_prefab_button);
    CHECK_FALSE(model::is_prefab_modified(state));
    editor.click(close_prefab_button);
    CHECK(model::opened_prefab(state) == nullptr);
    CHECK(state.selection == model::select_actor(copy));
    CHECK(state.camera.focus.x == 3.f);
    CHECK(editor.speed_of(copy) == "9.0");
    CHECK(editor.speed_of(editor.crane) == "none");
    CHECK(*model::find_value(editor.prefabs()[0].actor.fields, "speed") == "1.0");
}

TEST_CASE("prefabs: Details shows the prefab's values, reverts and unpacks")
{
    PrefabEditor editor{};
    editor.save_as_prefab();
    // It starts from what the prefab has: 4, not the class's 2.5.
    CHECK(editor.run(
        "drag",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemDragWithDelta(details("##speed").c_str(), {5.f, 0.f});
            context->Yield(2);
        }));
    const f32 dragged{std::strtof(editor.speed_of(editor.crane).c_str(), nullptr)};
    CHECK(dragged > 4.f);
    CHECK(dragged < 5.f);
    editor.click(details("Revert"));
    CHECK(editor.speed_of(editor.crane) == "none");
    CHECK(editor.state.history.undo_label() == "Revert to Prefab");
    editor.click(details("Unpack"));
    CHECK(editor.speed_of(editor.crane) == "4.0");
    CHECK_FALSE(model::find_actor(active_scene(editor), editor.crane)->prefab.is_valid());
}

TEST_CASE("prefabs: a scale that was set on a copy is marked, and its arrow brings the prefab's back")
{
    PrefabEditor editor{};
    editor.save_as_prefab();
    const auto actor{[&] -> const model::Actor & { return *model::find_actor(active_scene(editor), editor.crane); }};
    const model::Guid root{actor().parts.at(0).guid};
    REQUIRE(model::set_transform(editor.state, root, {.scale = {2.f, 2.f, 2.f}}).has_value());
    model::end_merge(editor.state);
    REQUIRE(actor().has_own_scale);
    editor.click(details("Scale/" ICON_LC_UNDO_2 "##reset"));
    CHECK_FALSE(actor().has_own_scale);
    CHECK(actor().parts.at(0).transform.scale.x == 1.f);
    CHECK(editor.state.history.undo_label() == "Reset Scale");
}

TEST_CASE("prefabs: an instance's parts can be seen and not changed")
{
    PrefabEditor editor{};
    editor.save_as_prefab();
    const model::Actor before{*model::find_actor(active_scene(editor), editor.crane)};
    const auto lamp{std::ranges::find(before.parts, "Lamp", &model::Part::name)};
    REQUIRE(lamp != before.parts.end());
    editor.state.selection = model::select_part(editor.crane, lamp->guid);
    const u64 version_before{editor.state.history.version()};
    CHECK(editor.run(
        "drag",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            for (const char *const item : {"##intensity", "##enabled"})
            {
                CHECK(context->ItemExists(details(item).c_str()));
                CHECK((context->ItemInfo(details(item).c_str()).ItemFlags & ImGuiItemFlags_Disabled) != 0);
            }
            CHECK_FALSE(context->ItemExists(details(ICON_LC_PLUS " Component").c_str()));
            context->KeyPress(ImGuiKey_F2);
            context->Yield(2);
        }));
    CHECK_FALSE(editor.state.outliner.rename.has_value());
    CHECK(editor.state.history.version() == version_before);
    // The gizmo can't take it either.
    CHECK_FALSE(model::gizmo_target(editor.state).has_value());
    editor.state.selection = model::select_part(editor.crane, before.parts[0].guid);
    CHECK(model::gizmo_target(editor.state).has_value());
}

TEST_CASE("prefabs: closing one with changes asks, and the menu closes it without the viewport")
{
    PrefabEditor editor{};
    editor.save_as_prefab();
    REQUIRE(model::open_prefab(editor.state, editor.prefab).has_value());
    const model::Guid edited{active_scene(editor).actors.at(0).guid};
    REQUIRE(model::set_field(editor.state, {.object = edited}, "speed", "1.0").has_value());
    editor.click(close_prefab_button);
    REQUIRE(editor.state.prompt.has_value());
    editor.click("//Unsaved changes/Cancel");
    CHECK(model::opened_prefab(editor.state) != nullptr);
    CHECK(editor.run(
        "menu",
        [](ImGuiTestContext *const context)
        {
            context->MenuClick("//##MainMenuBar/File/###Close Prefab");
            context->Yield(2);
            context->ItemClick("//Unsaved changes/Don't Save");
            context->Yield(3);
        }));
    CHECK(model::opened_prefab(editor.state) == nullptr);
    CHECK(*model::find_value(editor.prefabs()[0].actor.fields, "speed") == "4.0");
}

TEST_CASE("prefabs: a field that names one has a list, and keeps a name that isn't in it")
{
    PrefabEditor editor{};
    editor.save_as_prefab();
    model::EditorState &state{editor.state};
    const model::Guid light{active_scene(editor).actors[0].guid};
    REQUIRE(model::add_behavior(state, light, "EditTestSwing").has_value());
    const auto load{[&]
                    {
                        const std::string *const value{
                            model::find_value(active_scene(editor).actors[0].behaviors.at(0).fields, "load")};
                        return value != nullptr ? *value : std::string{"none"};
                    }};
    const auto choose{[&](const std::string &item)
                      {
                          CHECK(editor.run(
                              "choose",
                              [&](ImGuiTestContext *const context)
                              {
                                  context->Yield(3);
                                  context->ItemClick(details("##load").c_str());
                                  context->Yield(2);
                                  context->ItemClick(("//$FOCUSED/" + item).c_str());
                                  context->Yield(2);
                              }));
                      }};
    choose("$$1/Edit Test Crane");
    CHECK(load() == R"("Edit Test Crane")");
    choose("$$0/None");
    CHECK(load() == R"("")");
    REQUIRE(model::set_field(state, {.object = light, .behavior = 0}, "load", R"("Gone")").has_value());
    model::end_merge(state);
    CHECK(editor.run(
        "open the list",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemClick(details("##load").c_str());
            context->Yield(2);
            CHECK(context->ItemExists("//$FOCUSED/$$2/Gone (missing)"));
            context->PopupCloseAll();
        }));
    CHECK(load() == R"("Gone")");
}

TEST_CASE("prefabs: instances, also of a missing prefab, and the prefab itself are drawn without a change")
{
    PrefabEditor editor{};
    editor.save_as_prefab();
    model::EditorState &state{editor.state};
    const auto draw_all{
        [&]
        {
            const u64 version_before{state.history.version()};
            const std::vector<model::Actor> actors{active_scene(editor).actors};
            for (const model::Actor &actor : actors)
            {
                std::vector<model::Selection> selections{model::select_actor(actor.guid)};
                for (const model::Part &part : actor.parts)
                {
                    selections.push_back(model::select_part(actor.guid, part.guid));
                }
                for (u32 i{0}; i < actor.behaviors.size(); ++i)
                {
                    selections.push_back(model::select_behavior(actor.guid, i));
                }
                for (const model::Selection &selection : selections)
                {
                    state.selection = selection;
                    REQUIRE(editor.run("draw", [](ImGuiTestContext *const context) { context->Yield(2); }));
                    CHECK(state.selection == selection);
                }
            }
            CHECK(state.history.version() == version_before);
            CHECK(state.problem.empty());
        }};
    draw_all();
    REQUIRE(model::open_prefab(state, editor.prefab).has_value());
    draw_all();
    model::close_prefab(state);
    REQUIRE(model::save_open_project(state));
    std::filesystem::remove_all(editor.folder.path() / "Prefabs");
    auto loaded{model::load_project(editor.folder.path() / "Ship.primal")};
    REQUIRE(loaded.has_value());
    state.project = *std::move(loaded);
    REQUIRE(model::is_prefab_missing(*model::find_actor(active_scene(editor), editor.crane)));
    draw_all();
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
