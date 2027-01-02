// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Canvas.h"
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "Gizmo.h"
#include "ImGuiBackend.h"
#include "Layout.h"
#include "Model/AssetFile.h"
#include "Model/ClassFields.h"
#include "Model/ClassProbe.h"
#include "Model/EditorCamera.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/GizmoDrag.h"
#include "Model/Guid.h"
#include "Model/Import.h"
#include "Model/NewActor.h"
#include "Model/PartComponents.h"
#include "Model/PathText.h"
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/PrefabInstances.h"
#include "Model/ProjectActions.h"
#include "Model/ProjectAssets.h"
#include "Model/ViewLayout.h"
#include "Model/ViewportState.h"
#include "Panels/EditorUi.h"
#include "Panels/Outliner.h"
#include "Panels/Registry.h"
#include "Panels/Viewport.h"
#include "Platform/Platform.h"
#include "PngFile.h"
#include "TestPictures.h"
#include "Theme.h"
#include "UiTestEngine.h"
#include "Utilities/MathSimd.h"
#include "Utilities/MathTypes.h"

#include <IconsLucide.h>
#include <doctest.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_te_context.h>
#include <imgui_te_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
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
        return session.run(
            name,
            std::move(test),
            [this]
            {
                panels::draw_editor_ui(state);
                // As the app does, but with an answer that needs no renderer.
                if (const std::optional<model::ViewPick> pick{std::exchange(state.viewport.pick, std::nullopt)})
                {
                    picks.push_back(*pick);
                    if (on_pick)
                    {
                        on_pick(*pick);
                    }
                }
            });
    }

    [[nodiscard]] auto open_name() const -> std::string
    {
        return state.project ? state.project->name : std::string{};
    }

    ui_test::Session session;
    model::EditorState state{};
    std::vector<model::ViewPick> picks; // the clicks that the renderer would be asked about
    std::function<void(const model::ViewPick &)> on_pick;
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
    const model::ViewportState &views{editor.state.viewport};
    CHECK(std::ranges::all_of(views.views, &model::ViewState::is_visible));
    // Side by side with the splitter between them.
    CHECK(views.views[0].wanted_size.x + views.views[1].wanted_size.x + 1 == static_cast<u32>(viewport->Size.x));
    CHECK(views.views[0].wanted_size.y == views.views[1].wanted_size.y);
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
    CHECK_FALSE(model::is_any_view_visible(editor.state.viewport));
    CHECK_FALSE(panels::is_panel_open(panel_index("Viewport")));
    CHECK(editor.run(
        "open",
        [](ImGuiTestContext *const context)
        {
            context->MenuClick("//##MainMenuBar/View/Viewport");
            context->Yield(2);
        }));
    CHECK(model::is_any_view_visible(editor.state.viewport));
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
            context->ItemDragWithDelta("##view3", {50.f, 0.f});
        }));
    CHECK(
        editor.state.viewport.views[3].camera.front().x ==
        start.front().x); // a plain left drag is for selecting, later
    CHECK(window("Viewport")->DockIsActive);
    CHECK(editor.run(
        "middle drag",
        [](ImGuiTestContext *const context)
        {
            context->MouseMove("//###Viewport/##view3");
            context->MouseDown(ImGuiMouseButton_Middle);
            context->MouseMoveToPos({ImGui::GetMousePos().x + 60.f, ImGui::GetMousePos().y});
            context->MouseUp(ImGuiMouseButton_Middle);
        }));
    CHECK(editor.state.viewport.views[3].camera.front().x < start.front().x);
    CHECK(editor.state.viewport.views[3].camera.focus.x == doctest::Approx(start.focus.x));

    const math::v3 eye{editor.state.viewport.views[3].camera.position()};
    CHECK(editor.run(
        "fly",
        [](ImGuiTestContext *const context)
        {
            context->MouseMove("//###Viewport/##view3");
            context->KeyDown(ImGuiKey_W); // without the right button W does nothing
            context->Yield(3);
            context->KeyUp(ImGuiKey_W);
        }));
    CHECK(editor.state.viewport.views[3].camera.position().z == doctest::Approx(eye.z));
    CHECK(editor.run(
        "fly",
        [](ImGuiTestContext *const context)
        {
            context->MouseMove("//###Viewport/##view3");
            context->MouseDown(ImGuiMouseButton_Right);
            context->KeyDown(ImGuiKey_W);
            context->Yield(10);
            context->KeyUp(ImGuiKey_W);
            context->MouseUp(ImGuiMouseButton_Right);
            context->MouseWheelY(1.f);
            context->Yield(2);
        }));
    CHECK(editor.state.viewport.views[3].camera.position().z > eye.z);
    CHECK(editor.state.viewport.views[3].camera.distance < start.distance);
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
    CHECK(panels::viewport_lines(state, state.viewport.views[3].camera, {.x = 800.f, .y = 600.f}).size() > 100);
    CHECK(panels::viewport_lines(state, state.viewport.views[3].camera, {}).empty());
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
    const model::EditorCamera camera_before{state.viewport.views[3].camera};
    // The gizmo's center is the middle of the picture, where the camera looks; its X handle points to the left, since
    // the camera looks along +Z.
    const auto drag{[](ImGuiTestContext *const context, const f32 by, const bool with_alt)
                    {
                        context->Yield(3);
                        const ImGuiTestItemInfo canvas{context->ItemInfo("//###Viewport/##view3")};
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
    CHECK(state.viewport.views[3].camera.front().x == camera_before.front().x);
    CHECK_FALSE(state.gizmo.drag.has_value());
    REQUIRE(model::undo(state));
    CHECK(transform() == model::Transform{});

    CHECK(editor.run("alt orbits", [&](ImGuiTestContext *const context) { drag(context, 60.f, true); }));
    CHECK(transform() == model::Transform{});
    CHECK(state.viewport.views[3].camera.front().x != camera_before.front().x);
    state.viewport.views[3].camera = camera_before;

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
            context->ItemClick("//###Viewport/view 3/" ICON_LC_ROTATE_3D "##rotate");
            context->ItemClick("//###Viewport/view 3/" ICON_LC_GLOBE "##world");
            context->Yield(2);
        }));
    CHECK(state.gizmo.operation == model::GizmoOperation::rotate);
    CHECK(state.gizmo.space == model::GizmoSpace::local);
}

constexpr std::array<const char *, model::view_count>
    view_items{"//###Viewport/##view0", "//###Viewport/##view1", "//###Viewport/##view2", "//###Viewport/##view3"};

auto view_center(ImGuiTestContext *const context, const u32 view) -> ImVec2
{
    return context->ItemInfo(view_items.at(view)).RectFull.GetCenter();
}

// From a place near the center of a view, by so many pixels.
auto drag_in_view(
    ImGuiTestContext *const context,
    const u32 view,
    const ImVec2 from,
    const ImVec2 by,
    const ImGuiMouseButton button = ImGuiMouseButton_Left) -> void
{
    context->Yield(2);
    const ImVec2 center{view_center(context, view)};
    context->MouseMoveToPos({center.x + from.x, center.y + from.y});
    context->Yield(2);
    context->MouseDown(button);
    context->Yield(2);
    context->MouseMoveToPos({center.x + from.x + by.x, center.y + from.y + by.y});
    context->Yield(2);
    context->MouseUp(button);
    context->Yield(2);
}

// A scene with a selected box at the origin, which the gizmos change.
struct BoxEditor : Editor
{
    BoxEditor()
    {
        open_scene(*this);
        model::Actor made{model::make_actor_of_part("actor::MeshPart")};
        box = made.guid;
        REQUIRE(model::add_actor(state, std::move(made)).has_value());
    }
    [[nodiscard]] auto transform() const -> model::Transform
    {
        const model::Actor *const actor{model::find_actor(active_scene(*this), box)};
        return actor != nullptr ? actor->parts.at(0).transform : model::Transform{};
    }

    model::Guid box;
};

// From the center of a view.
auto click_in_view(
    ImGuiTestContext *const context,
    const u32 view,
    const ImVec2 from,
    const int count = 1,
    const ImVec2 jitter = {}) -> void
{
    context->Yield(2);
    // Not a double click with the one before.
    context->SleepNoSkip(1.f, 0.1f);
    const ImVec2 center{view_center(context, view)};
    const ImVec2 place{center.x + from.x, center.y + from.y};
    context->MouseMoveToPos(place);
    for (int i{0}; i < count; ++i)
    {
        context->Yield();
        context->Inputs->MouseButtonsValue = 1;
        context->Yield();
        context->Inputs->MousePosValue = {place.x + jitter.x, place.y + jitter.y};
        context->Yield();
        context->Inputs->MouseButtonsValue = 0;
        context->Yield();
        context->Inputs->MousePosValue = place;
    }
    context->Yield(2);
}

TEST_CASE("picking: a click in a view asks for what is there, and nothing else does")
{
    BoxEditor editor{};
    editor.state.selection = {};
    CHECK(editor.run(
        "click", [](ImGuiTestContext *const context) { click_in_view(context, 1, {30.f, -20.f}, 1, {2.f, 1.f}); }));
    REQUIRE(editor.picks.size() == 1);
    const math::u32v2 size{editor.state.viewport.views[1].wanted_size};
    CHECK(editor.picks[0].view == 1);
    // Where the button went down.
    CHECK(std::abs(editor.picks[0].position.x - static_cast<f32>(size.x) * 0.5f - 30.f) <= 1.f);
    CHECK(std::abs(editor.picks[0].position.y - static_cast<f32>(size.y) * 0.5f + 20.f) <= 1.f);
    CHECK_FALSE(editor.picks[0].is_toggle);
    CHECK_FALSE(editor.picks[0].is_part);

    editor.picks.clear();
    CHECK(editor.run(
        "not a click",
        [](ImGuiTestContext *const context)
        {
            drag_in_view(context, 3, {80.f, 60.f}, {}, ImGuiMouseButton_Right);
            drag_in_view(context, 3, {80.f, 60.f}, {}, ImGuiMouseButton_Middle);
            drag_in_view(context, 3, {80.f, 60.f}, {50.f, 0.f}, ImGuiMouseButton_Right);
            drag_in_view(context, 3, {80.f, 60.f}, {50.f, 0.f});
            context->KeyDown(ImGuiMod_Alt);
            click_in_view(context, 3, {80.f, 60.f});
            context->KeyUp(ImGuiMod_Alt);
            context->ItemClick("//###Viewport/view 3/" ICON_LC_ROTATE_3D "##rotate");
            context->ItemClick("//###Viewport/view 3/##cube");
            context->Yield(2);
        }));
    CHECK(editor.picks.empty());
    // A drag that comes back is one all the same.
    CHECK(editor.run(
        "back",
        [](ImGuiTestContext *const context)
        {
            const ImVec2 center{view_center(context, 3)};
            context->MouseMoveToPos({center.x + 80.f, center.y + 60.f});
            context->MouseDown();
            context->MouseMoveToPos({center.x + 140.f, center.y + 60.f});
            context->MouseMoveToPos({center.x + 80.f, center.y + 60.f});
            context->MouseUp();
            context->Yield(2);
        }));
    CHECK(editor.picks.empty());
}

TEST_CASE("picking: a double click asks for the part, and with Ctrl it is two clicks")
{
    BoxEditor editor{};
    editor.state.selection = {};
    CHECK(editor.run("double", [](ImGuiTestContext *const context) { click_in_view(context, 3, {100.f, 60.f}, 2); }));
    REQUIRE(editor.picks.size() == 2);
    CHECK_FALSE(editor.picks[0].is_part);
    CHECK(editor.picks[1].is_part);
    editor.picks.clear();
    CHECK(editor.run(
        "Ctrl",
        [](ImGuiTestContext *const context)
        {
            context->KeyDown(ImGuiMod_Ctrl);
            click_in_view(context, 3, {100.f, 60.f}, 2);
            context->KeyUp(ImGuiMod_Ctrl);
        }));
    REQUIRE(editor.picks.size() == 2);
    for (const model::ViewPick &pick : editor.picks)
    {
        CHECK(pick.is_toggle);
        CHECK_FALSE(pick.is_part);
    }
}

TEST_CASE("picking: a click on the gizmo selects nothing, also when the gizmo has just come")
{
    BoxEditor editor{};
    for (const model::GizmoOperation operation :
         {model::GizmoOperation::move, model::GizmoOperation::rotate, model::GizmoOperation::scale})
    {
        CAPTURE(static_cast<u32>(operation));
        editor.state.gizmo.operation = operation;
        editor.state.selection = model::select_actor(editor.box);
        editor.picks.clear();
        // The X handle; the outer ring for turning is around the center, a little larger than the handles are long.
        CHECK(editor.run(
            "handle",
            [&](ImGuiTestContext *const context)
            {
                const bool is_ring{operation == model::GizmoOperation::rotate};
                for (int x{40}; x < 100; x += is_ring ? 4 : 100)
                {
                    click_in_view(context, 3, {static_cast<f32>(-x), 0.f});
                }
            }));
        if (operation == model::GizmoOperation::rotate)
        {
            CHECK(editor.picks.size() < 15); // the clicks beside the ring's line
        }
        else
        {
            CHECK(editor.picks.empty());
        }
        CHECK(editor.state.selection == model::select_actor(editor.box));
        CHECK(editor.transform() == model::Transform{});
        // Beside it.
        editor.picks.clear();
        CHECK(editor.run("beside", [](ImGuiTestContext *const context) { click_in_view(context, 3, {130.f, 90.f}); }));
        CHECK(editor.picks.size() == 1);
    }

    // The first click selects the box, and its gizmo is under the second one, which moves a little.
    editor.state.gizmo.operation = model::GizmoOperation::move;
    editor.state.selection = {};
    editor.picks.clear();
    editor.on_pick = [&](const model::ViewPick &) { editor.state.selection = model::select_actor(editor.box); };
    CHECK(editor.run(
        "double click", [](ImGuiTestContext *const context) { click_in_view(context, 3, {}, 2, {3.f, 0.f}); }));
    REQUIRE(editor.picks.size() == 2);
    CHECK(editor.picks[1].is_part);
    CHECK(editor.transform() == model::Transform{});
    // Two clicks on the gizmo are not a double click on the box.
    editor.picks.clear();
    CHECK(editor.run("on the gizmo", [](ImGuiTestContext *const context) { click_in_view(context, 3, {}, 2); }));
    CHECK(editor.picks.empty());
}

TEST_CASE("picking: a click on a light selects it at once")
{
    Editor editor{};
    open_scene(editor);
    const model::Guid lamp{
        model::add_actor(editor.state, model::make_actor_of_part("actor::PointLightPart")).value_or(model::Guid{})};
    editor.state.selection = {};
    CHECK(editor.run("light", [](ImGuiTestContext *const context) { click_in_view(context, 0, {}); }));
    CHECK(editor.state.selection == model::select_actor(lamp));
    CHECK(editor.picks.empty());
}

TEST_CASE("viewport: each view's grid lies in the plane that it faces")
{
    const ui_test::Session session{};
    const model::EditorState state{};
    constexpr math::v2 size{.x = 800.f, .y = 600.f};
    using enum ui::Color;
    struct Expected
    {
        model::ViewKind kind;
        ui::Color across;
        ui::Color upwards;
    };
    for (const auto &[kind, across, upwards] : {
             Expected{.kind = model::ViewKind::top, .across = axis_x, .upwards = axis_z},
             Expected{.kind = model::ViewKind::bottom, .across = axis_x, .upwards = axis_z},
             Expected{.kind = model::ViewKind::front, .across = axis_x, .upwards = axis_y},
             Expected{.kind = model::ViewKind::back, .across = axis_x, .upwards = axis_y},
             Expected{.kind = model::ViewKind::left, .across = axis_z, .upwards = axis_y},
             Expected{.kind = model::ViewKind::right, .across = axis_z, .upwards = axis_y},
         })
    {
        CAPTURE(model::view_kind_name(kind));
        model::EditorCamera camera{};
        camera.set_kind(kind, size.x / size.y);
        u32 horizontal_count{0};
        u32 vertical_count{0};
        for (const ui::CanvasLine &line : panels::viewport_lines(state, camera, size))
        {
            const bool is_horizontal{std::abs(line.a.y - line.b.y) < 0.1f && std::abs(line.a.x - line.b.x) > 1.f};
            const bool is_vertical{std::abs(line.a.x - line.b.x) < 0.1f && std::abs(line.a.y - line.b.y) > 1.f};
            horizontal_count += is_horizontal ? 1 : 0;
            vertical_count += is_vertical ? 1 : 0;
            if (is_horizontal && std::abs(line.a.y - size.y / 2.f) < 0.1f)
            {
                CHECK(line.color == ui::color(across));
            }
            if (is_vertical && std::abs(line.a.x - size.x / 2.f) < 0.1f)
            {
                CHECK(line.color == ui::color(upwards));
            }
        }
        CHECK(horizontal_count == 101);
        CHECK(vertical_count == 101);
    }
}

TEST_CASE("viewport: the splitters follow the mouse, stop at the smallest view, and a double click centers them")
{
    Editor editor{};
    const model::ViewLayout &layout{editor.state.viewport.layout};
    const auto &views{editor.state.viewport.views};
    CHECK(editor.run("start", [](ImGuiTestContext *const context) { context->Yield(3); }));
    const math::u32v2 before{views[0].wanted_size};
    CHECK(editor.run(
        "columns",
        [](ImGuiTestContext *const context)
        {
            const ImRect bar{context->ItemInfo("//###Viewport/##split_x").RectFull};
            context->MouseMoveToPos({bar.GetCenter().x, bar.Min.y + 60.f});
            context->MouseDown();
            context->MouseMoveToPos({bar.GetCenter().x + 100.f, bar.Min.y + 60.f});
            context->MouseUp();
            context->Yield(2);
        }));
    CHECK(std::abs(static_cast<f32>(views[0].wanted_size.x) - static_cast<f32>(before.x) - 100.f) <= 1.f);
    CHECK(views[2].wanted_size.x == views[0].wanted_size.x);
    CHECK(views[0].wanted_size.y == before.y);
    CHECK(window("Viewport")->DockIsActive);

    CHECK(editor.run(
        "past the limit and back",
        [&](ImGuiTestContext *const context)
        {
            const ImRect bar{context->ItemInfo("//###Viewport/##split_y").RectFull};
            const ImVec2 start{bar.Min.x + 60.f, bar.GetCenter().y};
            context->MouseMoveToPos(start);
            context->MouseDown();
            context->MouseMoveToPos({start.x, start.y - static_cast<f32>(before.y) - 50.f});
            context->Yield(2);
            IM_CHECK_EQ(views[0].wanted_size.y, 64u);
            context->MouseMoveToPos({start.x, start.y - 20.f});
            context->Yield(2);
            context->MouseUp();
            context->Yield(2);
        }));
    CHECK(std::abs(static_cast<f32>(views[0].wanted_size.y) - static_cast<f32>(before.y) + 20.f) <= 1.f);

    CHECK(editor.run(
        "center",
        [](ImGuiTestContext *const context)
        {
            const ImRect bar{context->ItemInfo("//###Viewport/##split_x").RectFull};
            context->MouseMoveToPos({bar.GetCenter().x, bar.Min.y + 60.f});
            context->MouseClick();
            // Held a while: the line must not go back to the mouse. MouseDown() would make it a single click.
            context->Inputs->MouseButtonsValue = 1;
            context->Yield(3);
            context->MouseUp();
            context->Yield(3);
        }));
    CHECK(layout.split_x == 0.5f);
    CHECK(layout.split_y != 0.5f);
    CHECK(editor.run(
        "both",
        [](ImGuiTestContext *const context)
        {
            const ImVec2 cross{context->ItemInfo("//###Viewport/##split_xy").RectFull.GetCenter()};
            context->MouseMoveToPos(cross);
            context->MouseDown();
            context->MouseMoveToPos({cross.x - 50.f, cross.y + 70.f});
            context->MouseUp();
            context->Yield(2);
        }));
    CHECK(std::abs(static_cast<f32>(views[0].wanted_size.x) - static_cast<f32>(before.x) + 50.f) <= 1.f);
    CHECK(std::abs(static_cast<f32>(views[0].wanted_size.y) - static_cast<f32>(before.y) - 50.f) <= 1.f);
    CHECK(editor.run(
        "center both",
        [](ImGuiTestContext *const context)
        {
            context->MouseMoveToPos(context->ItemInfo("//###Viewport/##split_xy").RectFull.GetCenter());
            context->MouseDoubleClick();
            context->Yield(3);
        }));
    CHECK(layout == model::ViewLayout{});
}

TEST_CASE("viewport: Alt+W and the button give the panel to one view and back")
{
    Editor editor{};
    model::ViewportState &viewport{editor.state.viewport};
    const auto press{[](ImGuiTestContext *const context, const u32 view)
                     {
                         context->Yield(2);
                         context->MouseMoveToPos(view_center(context, view));
                         context->Yield(2);
                         context->KeyPress(ImGuiMod_Alt | ImGuiKey_W);
                         context->Yield(3);
                     }};
    const model::GizmoOperation operation{model::GizmoOperation::rotate};
    editor.state.gizmo.operation = operation;
    CHECK(editor.run("maximize", [&](ImGuiTestContext *const context) { press(context, 1); }));
    CHECK(viewport.layout.maximized == 1u);
    CHECK(viewport.views[1].is_visible);
    CHECK_FALSE(viewport.views[0].is_visible);
    CHECK_FALSE(viewport.views[3].is_visible);
    CHECK(viewport.views[1].wanted_size.x == static_cast<u32>(window("Viewport")->Size.x));
    CHECK(model::active_view(viewport) == 1);
    CHECK(editor.state.gizmo.operation == operation); // W alone is Move
    CHECK(editor.run("restore", [&](ImGuiTestContext *const context) { press(context, 1); }));
    CHECK_FALSE(viewport.layout.maximized.has_value());
    CHECK(std::ranges::all_of(viewport.views, &model::ViewState::is_visible));
    const auto click{[](ImGuiTestContext *const context)
                     {
                         context->ItemClick("//###Viewport/view 2/###maximize");
                         context->Yield(3);
                     }};
    CHECK(editor.run("button", click));
    CHECK(viewport.layout.maximized == 2u);
    CHECK(editor.run("button again", click));
    CHECK_FALSE(viewport.layout.maximized.has_value());
}

TEST_CASE("viewport: a view's menu changes what it shows")
{
    Editor editor{};
    const model::ViewportState &viewport{editor.state.viewport};
    const auto choose{[&](const char *const kind)
                      {
                          CHECK(editor.run(
                              kind,
                              [kind](ImGuiTestContext *const context)
                              {
                                  context->Yield(2);
                                  context->ItemClick("//###Viewport/view 1/###kind");
                                  context->Yield(2);
                                  context->ItemClick((std::string{"//$FOCUSED/"} + kind).c_str());
                                  context->Yield(2);
                              }));
                      }};
    choose("Right");
    CHECK(viewport.views[1].camera.kind == model::ViewKind::right);
    CHECK(viewport.layout.kinds[1] == model::ViewKind::right);
    CHECK(viewport.views[0].camera.kind == model::ViewKind::top);
    choose("Perspective");
    CHECK(viewport.views[1].camera.kind == model::ViewKind::perspective);
    CHECK(viewport.views[1].camera.orientation.x == doctest::Approx(model::EditorCamera{}.orientation.x));
}

TEST_CASE("viewport: input goes to the view under the mouse, and a drag stays in its view")
{
    Editor editor{};
    model::ViewportState &viewport{editor.state.viewport};
    CHECK(editor.run(
        "pan in Top, far into Front",
        [](ImGuiTestContext *const context)
        { drag_in_view(context, 0, {30.f, 20.f}, {500.f, 10.f}, ImGuiMouseButton_Middle); }));
    const model::EditorCamera top{viewport.views[0].camera};
    CHECK(top.kind == model::ViewKind::top);
    // What was under the mouse stays under it.
    const f32 unit{top.view_width / static_cast<f32>(viewport.views[0].wanted_size.x)};
    CHECK(top.focus.x == doctest::Approx(-500.f * unit).epsilon(0.01));
    CHECK(top.focus.z == doctest::Approx(-10.f * unit).epsilon(0.05));
    CHECK(viewport.views[1].camera.focus.x == 0.f);
    CHECK(viewport.views[3].camera.focus.x == 0.f);

    CHECK(editor.run(
        "wheel in Front",
        [](ImGuiTestContext *const context)
        {
            const ImVec2 center{view_center(context, 1)};
            context->MouseMoveToPos({center.x + 100.f, center.y - 50.f});
            context->MouseWheelY(2.f);
            context->Yield(2);
        }));
    const model::EditorCamera front{viewport.views[1].camera};
    CHECK(front.view_width < 20.f);
    CHECK(front.focus.x > 0.f); // toward the mouse
    CHECK(front.focus.y > 0.f);
    CHECK(viewport.views[0].camera.view_width == 20.f);
    CHECK(model::active_view(viewport) == 1);

    CHECK(editor.run(
        "right drag and W in Left",
        [](ImGuiTestContext *const context)
        {
            context->KeyDown(ImGuiKey_W);
            drag_in_view(context, 2, {50.f, 20.f}, {40.f, 10.f}, ImGuiMouseButton_Right);
            context->KeyUp(ImGuiKey_W);
        }));
    CHECK(viewport.views[2].camera.kind == model::ViewKind::left);
    CHECK(viewport.views[2].camera.focus.x == 0.f);
    CHECK(editor.run(
        "Alt + left drag in Left",
        [](ImGuiTestContext *const context)
        {
            context->KeyDown(ImGuiMod_Alt);
            drag_in_view(context, 2, {50.f, 20.f}, {40.f, 10.f});
            context->KeyUp(ImGuiMod_Alt);
        }));
    CHECK(viewport.views[2].camera.kind == model::ViewKind::user);
    CHECK(viewport.layout.kinds[2] == model::ViewKind::left);
}

constexpr std::array<const char *, model::view_count> cube_items{
    "//###Viewport/view 0/##cube",
    "//###Viewport/view 1/##cube",
    "//###Viewport/view 2/##cube",
    "//###Viewport/view 3/##cube"};

// On a view's cube, from its center in shares of its size.
auto move_to_cube(ImGuiTestContext *const context, const u32 view, const ImVec2 from) -> void
{
    context->Yield(2);
    const ImRect cube{context->ItemInfo(cube_items.at(view)).RectFull};
    context->MouseMoveToPos(
        {cube.GetCenter().x + from.x * cube.GetWidth(), cube.GetCenter().y + from.y * cube.GetHeight()});
    context->Yield(2);
}

auto click_cube(ImGuiTestContext *const context, const u32 view, const ImVec2 from) -> void
{
    move_to_cube(context, view, from);
    context->MouseClick();
}

// The frames that a turn takes, and some more.
constexpr int turn_frames{45};

TEST_CASE("view cube: a click on a face turns the view to it, around the focus")
{
    Editor editor{};
    model::ViewportState &viewport{editor.state.viewport};
    model::EditorCamera &top{viewport.views[0].camera};
    top.pan(3.f, 1.f);
    const math::v3 focus{top.focus};
    top.orbit(0.f, 0.7f); // the cube's front face shows below its center
    REQUIRE(top.kind == model::ViewKind::user);
    CHECK(editor.run(
        "the front face",
        [&](ImGuiTestContext *const context)
        {
            click_cube(context, 0, {0.f, 0.2f});
            context->Yield(3);
            IM_CHECK(top.kind == model::ViewKind::user); // on the way
            context->Yield(turn_frames);
        }));
    CHECK(top.kind == model::ViewKind::front);
    CHECK(viewport.layout.kinds[0] == model::ViewKind::front);
    CHECK(top.focus.x == focus.x);
    CHECK(top.focus.z == focus.z);
    CHECK(top.view_width == model::EditorCamera{}.view_width);
    CHECK(viewport.views[1].camera.kind == model::ViewKind::front);
    CHECK(model::active_view(viewport) == 0);

    // A hand that shakes a little still clicks.
    CHECK(editor.run(
        "the same face",
        [&](ImGuiTestContext *const context)
        {
            move_to_cube(context, 2, {});
            context->MouseDown();
            context->Yield(2);
            const ImVec2 at{ImGui::GetIO().MousePos};
            context->MouseMoveToPos({at.x + 2.f, at.y + 1.f});
            context->Yield(2);
            IM_CHECK(viewport.views[2].camera.kind == model::ViewKind::left);
            context->MouseUp();
            context->Yield(turn_frames);
        }));
    CHECK(viewport.views[2].camera.kind == model::ViewKind::left);

    const model::EditorCamera &perspective{viewport.views[3].camera};
    const math::v3 before{perspective.front()};
    CHECK(editor.run(
        "perspective, shaking",
        [](ImGuiTestContext *const context)
        {
            move_to_cube(context, 3, {});
            context->MouseDown();
            context->Yield(2);
            const ImVec2 at{ImGui::GetIO().MousePos};
            context->MouseMoveToPos({at.x + 2.f, at.y + 1.f});
            context->MouseUp();
            context->Yield(turn_frames);
        }));
    CHECK(before.y < -0.1f);
    CHECK(std::abs(perspective.front().y) < 0.001f); // straight at the face that it looked down on
    CHECK(perspective.front().z == doctest::Approx(1.f).epsilon(0.001));
    CHECK(perspective.kind == model::ViewKind::perspective);
}

TEST_CASE("view cube: a drag orbits as Alt and the mouse do, and leaves the object alone")
{
    BoxEditor editor{};
    model::ViewportState &viewport{editor.state.viewport};
    const auto drag_cube{[&](const u32 view, const ImVec2 by)
                         {
                             CHECK(editor.run(
                                 "drag",
                                 [&](ImGuiTestContext *const context)
                                 {
                                     move_to_cube(context, view, {});
                                     const ImVec2 at{ImGui::GetIO().MousePos};
                                     context->MouseDown();
                                     context->Yield(3); // held still: nothing turns
                                     context->MouseMoveToPos({at.x + by.x, at.y + by.y});
                                     context->Yield(2);
                                     context->MouseUp();
                                     context->Yield(turn_frames);
                                 }));
                         }};
    const model::EditorCamera before{viewport.views[3].camera};
    drag_cube(3, {60.f, 200.f}); // far out of the cube
    model::EditorCamera orbited{before};
    orbited.orbit(-60.f * 0.005f, -200.f * 0.005f);
    const math::v3 front{viewport.views[3].camera.front()};
    CHECK(front.x == doctest::Approx(orbited.front().x).epsilon(0.03));
    CHECK(front.y == doctest::Approx(orbited.front().y).epsilon(0.03));
    CHECK(front.z == doctest::Approx(orbited.front().z).epsilon(0.03));

    // Straight down, where no direction is up.
    drag_cube(0, {40.f, -80.f});
    const model::EditorCamera &top{viewport.views[0].camera};
    CHECK(top.kind == model::ViewKind::user);
    CHECK(viewport.layout.kinds[0] == model::ViewKind::top);
    CHECK(top.front().y > -0.95f);
    CHECK(top.front().y < -0.8f);
    CHECK(viewport.views[1].camera.kind == model::ViewKind::front);
    CHECK(editor.transform() == model::Transform{});
}

TEST_CASE("view cube: what else turns the view ends the cube's turn")
{
    Editor editor{};
    model::ViewportState &viewport{editor.state.viewport};
    model::EditorCamera &camera{viewport.views[3].camera};
    CHECK(editor.run(
        "a click, and an orbit on the way",
        [&](ImGuiTestContext *const context)
        {
            click_cube(context, 3, {});
            context->Yield(4);
            camera.orbit(0.5f, -0.3f);
            const math::v3 front{camera.front()};
            context->Yield(turn_frames);
            IM_CHECK_LT(std::abs(camera.front().x - front.x), 0.001f);
            IM_CHECK_LT(std::abs(camera.front().y - front.y), 0.001f);
            // The next click turns again.
            click_cube(context, 3, {});
            context->Yield(turn_frames);
            IM_CHECK_GT(std::abs(camera.front().y - front.y), 0.05f);
        }));
    CHECK(editor.run(
        "a click, and a drag of the cube on the way",
        [&](ImGuiTestContext *const context)
        {
            click_cube(context, 3, {0.f, -0.2f});
            context->Yield(4);
            const ImVec2 at{ImGui::GetIO().MousePos};
            context->MouseDown();
            context->MouseMoveToPos({at.x + 40.f, at.y + 30.f});
            context->Yield(2);
            const math::v3 front{camera.front()};
            context->MouseUp();
            context->Yield(turn_frames);
            IM_CHECK_LT(std::abs(camera.front().x - front.x), 0.001f);
            IM_CHECK_LT(std::abs(camera.front().y - front.y), 0.001f);
        }));
    CHECK(editor.run(
        "a click, and another kind on the way",
        [&](ImGuiTestContext *const context)
        {
            click_cube(context, 3, {0.f, -0.2f});
            context->Yield(4);
            model::set_view_kind(viewport, 3, model::ViewKind::bottom);
            context->Yield(turn_frames);
        }));
    CHECK(camera.kind == model::ViewKind::bottom);
}

TEST_CASE("view cube: a button that was pressed elsewhere doesn't use it")
{
    Editor editor{};
    const model::EditorCamera before{editor.state.viewport.views[3].camera};
    CHECK(editor.run(
        "from the view onto the cube",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            context->MouseMoveToPos(view_center(context, 3));
            context->MouseDown();
            context->Yield(2);
            context->MouseMoveToPos(context->ItemInfo(cube_items[3]).RectFull.GetCenter());
            context->Yield(2);
            context->MouseUp();
            context->Yield(turn_frames);
        }));
    CHECK(editor.state.viewport.views[3].camera.front().y == before.front().y);
    CHECK(editor.state.viewport.views[3].camera.front().x == before.front().x);
}

TEST_CASE("view cube: a view without the room for it has none")
{
    Editor editor{};
    const auto has_cube{[&](const u32 view)
                        {
                            bool is_there{false};
                            CHECK(editor.run(
                                "look",
                                [&](ImGuiTestContext *const context)
                                {
                                    context->Yield(3);
                                    is_there = context->ItemExists(cube_items.at(view));
                                }));
                            return is_there;
                        }};
    CHECK(has_cube(0));
    CHECK(has_cube(3));
    editor.state.viewport.layout.split_x = 0.2f; // the toolbar needs all of it
    CHECK_FALSE(has_cube(0));
    CHECK(has_cube(1));
    editor.state.viewport.layout.split_x = 0.5f;
    editor.state.viewport.layout.split_y = 0.01f;
    CHECK_FALSE(has_cube(1));
    CHECK(has_cube(3));
}

TEST_CASE("view cube: each face has the hue of its axis")
{
    Editor editor{};
    CHECK(editor.run("away from the cubes", [](ImGuiTestContext *const context) { context->Yield(3); }));
    for (const auto &[view, axis] :
         {std::pair{0u, ui::Color::axis_y}, std::pair{1u, ui::Color::axis_z}, std::pair{2u, ui::Color::axis_x}})
    {
        CAPTURE(view);
        ImRect cube{};
        CHECK(editor.run(
            "place", [&](ImGuiTestContext *const context) { cube = context->ItemInfo(cube_items.at(view)).RectFull; }));
        const auto strongest{[](const u32 packed)
                             {
                                 const std::array channels{packed & 0xffu, packed >> 8u & 0xffu, packed >> 16u & 0xffu};
                                 return std::ranges::max_element(channels) - channels.begin();
                             }};
        u32 count{0};
        for (const ImDrawVert &vertex : window("Viewport")->DrawList->VtxBuffer)
        {
            if (cube.Contains(vertex.pos) && vertex.col >> 24u == 0xffu)
            {
                ++count;
                CHECK(strongest(vertex.col) == strongest(ui::color(axis)));
            }
        }
        CHECK(count >= 9 * 4); // the face's panels
    }
}

TEST_CASE("viewport: each view shows the frame rate below its cube")
{
    Editor editor{};
    std::array<ImRect, model::view_count> cubes{};
    // What the panel draws below each cube.
    const auto count{
        [&]
        {
            std::array<u32, model::view_count> counts{};
            CHECK(editor.run(
                "look",
                [&](ImGuiTestContext *const context)
                {
                    context->Yield(3);
                    for (u32 i{0}; i < model::view_count; ++i)
                    {
                        const ImRect cube{context->ItemInfo(cube_items[i]).RectFull};
                        cubes[i] = {{cube.Min.x - 60.f, cube.Max.y + 1.f}, {cube.Max.x, cube.Max.y + 40.f}};
                    }
                    for (const ImDrawVert &vertex : window("Viewport")->DrawList->VtxBuffer)
                    {
                        for (u32 i{0}; i < model::view_count; ++i)
                        {
                            const bool is_light{(vertex.col & 0xffu) > 0x90u && (vertex.col >> 24u) > 0xf0u};
                            counts[i] += is_light && cubes[i].Contains(vertex.pos) ? 1 : 0;
                        }
                    }
                }));
            return counts;
        }};
    const auto without{count()};
    editor.state.frame_stats.add(1.f / 60.f);
    const auto with{count()};
    for (u32 i{0}; i < model::view_count; ++i)
    {
        CAPTURE(i);
        CHECK(with[i] == without[i] + 4 * 11); // the characters of "16.7 ms  60 FPS"
    }
}

TEST_CASE("viewport: a fly speed set in one view is the one of all")
{
    Editor editor{};
    const f32 before{editor.state.viewport.views[3].camera.fly_speed};
    CHECK(editor.run(
        "wheel while flying",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            context->MouseMoveToPos(view_center(context, 3));
            context->MouseDown(ImGuiMouseButton_Right);
            context->MouseWheelY(3.f);
            context->Yield(2);
            context->MouseUp(ImGuiMouseButton_Right);
        }));
    CHECK(editor.state.viewport.views[3].camera.fly_speed > before);
    CHECK(editor.state.viewport.views[0].camera.fly_speed == editor.state.viewport.views[3].camera.fly_speed);
}

TEST_CASE("viewport: a gizmo in an orthographic view moves in its plane only, as one undo step")
{
    BoxEditor editor{};
    const auto drag{
        [&](const u32 view, const ImVec2 from, const ImVec2 by) -> math::v3
        {
            CHECK(editor.run("drag", [&](ImGuiTestContext *const context) { drag_in_view(context, view, from, by); }));
            CHECK_FALSE(editor.state.gizmo.drag.has_value());
            const math::v3 moved{editor.transform().position};
            REQUIRE(model::undo(editor.state));
            CHECK(editor.transform() == model::Transform{});
            return moved;
        }};
    const auto &views{editor.state.viewport.views};
    CHECK(editor.run("start", [](ImGuiTestContext *const context) { context->Yield(3); }));
    const f32 unit{views[0].camera.view_width / static_cast<f32>(views[0].wanted_size.x)};

    // The square in the middle, in Top: X to the right, Z down.
    const math::v3 free{drag(0, {}, {60.f, 30.f})};
    CHECK(free.x == doctest::Approx(60.f * unit).epsilon(0.03));
    CHECK(free.z == doctest::Approx(30.f * unit).epsilon(0.03));
    CHECK(free.y == 0.f);
    // A handle: its own axis only.
    const math::v3 along_x{drag(0, {40.f, 0.f}, {50.f, 25.f})};
    CHECK(along_x.x == doctest::Approx(50.f * unit).epsilon(0.03));
    CHECK(along_x.y == 0.f);
    CHECK(along_x.z == 0.f);
    const math::v3 along_z{drag(0, {0.f, 14.f}, {0.f, 40.f})};
    CHECK(along_z.x == 0.f);
    CHECK(along_z.y == 0.f);
    CHECK(along_z.z == doctest::Approx(40.f * unit).epsilon(0.03));
    // Closer to the center ImGuizmo finds the Y axis, which points at the eye and must not be dragged.
    CHECK(editor.run(
        "axis to the eye",
        [](ImGuiTestContext *const context) { drag_in_view(context, 0, {0.f, 11.5f}, {0.f, 40.f}); }));
    CHECK(editor.transform() == model::Transform{});
    // Front: X to the right, Y up. Left looks along +X: Z to the right.
    const math::v3 up{drag(1, {0.f, -40.f}, {10.f, -30.f})};
    CHECK(up.x == 0.f);
    CHECK(up.y == doctest::Approx(30.f * unit).epsilon(0.03));
    CHECK(up.z == 0.f);
    const math::v3 side{drag(2, {40.f, 0.f}, {30.f, 5.f})};
    CHECK(side.x == 0.f);
    CHECK(side.y == 0.f);
    CHECK(side.z == doctest::Approx(30.f * unit).epsilon(0.03));
}

TEST_CASE("viewport: scaling and turning in an orthographic view")
{
    BoxEditor editor{};
    editor.state.gizmo.operation = model::GizmoOperation::scale;
    CHECK(editor.run(
        "scale", [](ImGuiTestContext *const context) { drag_in_view(context, 0, {40.f, 0.f}, {40.f, 0.f}); }));
    const math::v3 scale{editor.transform().scale};
    CHECK(scale.x == doctest::Approx(2.f).epsilon(0.05));
    CHECK(scale.y == 1.f);
    CHECK(scale.z == 1.f);
    REQUIRE(model::undo(editor.state));

    editor.state.gizmo.operation = model::GizmoOperation::rotate;
    CHECK(editor.run(
        "turn",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            // The ring around Y faces the eye.
            const ImVec2 center{view_center(context, 0)};
            constexpr f32 radius{64.f * 1.2f};
            context->MouseMoveToPos({center.x + radius, center.y});
            context->Yield(2);
            context->MouseDown();
            context->Yield(2);
            context->MouseMoveToPos({center.x + radius * 0.7071f, center.y + radius * 0.7071f});
            context->Yield(2);
            context->MouseUp();
            context->Yield(2);
        }));
    const math::v3 turned{editor.transform().rotation_degrees};
    CHECK(turned.x == doctest::Approx(0.f));
    CHECK(std::abs(turned.y) == doctest::Approx(45.f).epsilon(0.05));
    CHECK(turned.z == doctest::Approx(0.f));
}

TEST_CASE("viewport: a drag shows in the other views while it goes on, and belongs to one view")
{
    BoxEditor editor{};
    CHECK(editor.run(
        "drag",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            const ImVec2 center{view_center(context, 0)};
            context->MouseMoveToPos(center);
            context->Yield(2);
            context->MouseDown();
            context->Yield(2);
            // Across Front, whose own gizmo is in the way.
            context->MouseMoveToPos(view_center(context, 1));
            context->Yield(2);
            IM_CHECK(editor.state.gizmo.drag.has_value());
            IM_CHECK_EQ(editor.state.gizmo.drag->view, 0u);
            IM_CHECK_GT(editor.transform().position.x, 1.f);
            IM_CHECK_EQ(editor.transform().position.y, 0.f);
            context->MouseUp();
            context->Yield(2);
        }));
    CHECK_FALSE(editor.state.gizmo.drag.has_value());
    CHECK(editor.state.viewport.views[1].camera.focus.x == 0.f);
    REQUIRE(model::undo(editor.state));
    CHECK(editor.transform() == model::Transform{});
}

TEST_CASE("viewport: a drag in many steps is one undo step, in every view")
{
    BoxEditor editor{};
    for (u32 view{0}; view < 3; ++view)
    {
        CAPTURE(view);
        CHECK(editor.run(
            "drag",
            [&](ImGuiTestContext *const context)
            {
                context->Yield(3);
                const ImVec2 center{view_center(context, view)};
                context->MouseMoveToPos(center);
                context->Yield(2);
                context->MouseDown();
                for (u32 i{1}; i < 5; ++i)
                {
                    context->MouseMoveToPos({center.x + 15.f * static_cast<f32>(i), center.y});
                    context->Yield(2);
                    IM_CHECK(editor.state.gizmo.drag.has_value());
                    IM_CHECK_EQ(editor.state.gizmo.drag->view, view);
                }
                context->MouseUp();
                context->Yield(2);
            }));
        CHECK(editor.transform() != model::Transform{});
        REQUIRE(model::undo(editor.state));
        CHECK(editor.transform() == model::Transform{});
    }
}

TEST_CASE("viewport: a drag that is let go over another panel is over")
{
    BoxEditor editor{};
    for (const model::GizmoOperation operation :
         {model::GizmoOperation::move, model::GizmoOperation::rotate, model::GizmoOperation::scale})
    {
        CAPTURE(std::to_underlying(operation));
        editor.state.gizmo.operation = operation;
        const f32 from{operation == model::GizmoOperation::rotate ? 64.f * 1.2f : 40.f};
        CHECK(editor.run(
            "drag out",
            [&](ImGuiTestContext *const context)
            {
                context->Yield(3);
                const ImVec2 center{view_center(context, 0)};
                context->MouseMoveToPos({center.x + from, center.y});
                context->Yield(2);
                context->MouseDown();
                context->Yield(2);
                context->MouseMoveToPos(context->GetWindowByRef("//###Outliner")->Rect().GetCenter());
                context->Yield(2);
                IM_CHECK(editor.state.gizmo.drag.has_value());
                context->MouseUp();
                context->Yield(3);
            }));
        CHECK_FALSE(editor.state.gizmo.drag.has_value());
        REQUIRE(model::undo(editor.state));
    }
}

TEST_CASE("gizmo: one behind the camera leaves the drawing as it was")
{
    ui_test::Session session{};
    const model::EditorCamera camera{};
    int clips_before{0};
    int clips_after{0};
    CHECK(session.run(
        "behind",
        [](ImGuiTestContext *const context) { context->Yield(2); },
        [&]
        {
            ImGui::Begin("Behind");
            static_cast<void>(ui::canvas("##canvas", {}, {.x = 200.f, .y = 100.f}, {}));
            math::m4x4 matrix{};
            math::store(matrix, math::mat_identity());
            matrix._43 = -50.f;
            clips_before = ImGui::GetWindowDrawList()->_ClipRectStack.Size;
            const ui::GizmoView view{
                .size = {.x = 200.f, .y = 100.f}, .view = camera.view(), .projection = camera.gizmo_projection(2.f)};
            static_cast<void>(ui::gizmo("##canvas", view, ui::GizmoOperation::move, ui::GizmoSpace::world, matrix));
            clips_after = ImGui::GetWindowDrawList()->_ClipRectStack.Size;
            ImGui::End();
        }));
    CHECK(clips_before > 0);
    CHECK(clips_after == clips_before);
}

TEST_CASE("viewport: F shows what is selected in the view under the mouse")
{
    BoxEditor editor{};
    REQUIRE(
        model::set_transform(editor.state, active_scene(editor).actors[1].parts[0].guid, {.position = {.x = 30.f}})
            .has_value());
    CHECK(editor.run(
        "F over Top",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            context->MouseMoveToPos(view_center(context, 0));
            context->Yield(2);
            context->KeyPress(ImGuiKey_F);
            context->Yield(2);
        }));
    CHECK(editor.state.viewport.views[0].camera.focus.x == doctest::Approx(30.f));
    CHECK(editor.state.viewport.views[0].camera.view_width < 20.f);
    CHECK(editor.state.viewport.views[3].camera.focus.x == 0.f);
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
    model::active_camera(editor.state.viewport).focus = {.x = 1.f, .y = 2.f, .z = 3.f};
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

TEST_CASE("outliner: Ctrl and Shift select several actors, and Delete removes them in one step")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    std::vector<model::Guid> all{light};
    for (u32 i{0}; i < 4; ++i)
    {
        all.push_back(model::add_actor(editor.state, model::make_actor("actor::Actor")).value_or(model::Guid{}));
    }
    const auto click{[&](const char *const name, const u32 index, const ImGuiKeyChord keys)
                     {
                         CHECK(editor.run(
                             name,
                             [&](ImGuiTestContext *const context)
                             {
                                 context->Yield(3);
                                 context->KeyDown(keys);
                                 context->ItemClick(tree_row(all[index]).c_str());
                                 context->KeyUp(keys);
                                 context->Yield(3);
                             }));
                     }};
    const auto selected{[&](const std::vector<u32> &indices)
                        {
                            std::vector<model::Guid> guids;
                            guids.reserve(indices.size());
                            for (const u32 index : indices)
                            {
                                guids.push_back(all[index]);
                            }
                            return editor.state.selection == model::select_actors(guids);
                        }};
    click("one", 1, ImGuiMod_None);
    CHECK(selected({1}));
    click("and another", 3, ImGuiMod_Ctrl);
    CHECK(selected({1, 3}));
    click("without it", 3, ImGuiMod_Ctrl);
    CHECK(selected({1}));
    click("from there down", 3, ImGuiMod_Shift);
    CHECK(selected({1, 2, 3}));
    // From where the first range began, not from where it ended.
    click("and up", 0, ImGuiMod_Shift);
    CHECK(selected({1, 0}));
    click("one more", 3, ImGuiMod_Ctrl);
    CHECK(selected({1, 0, 3}));
    click("from that one", 4, ImGuiMod_Shift);
    CHECK(selected({3, 4}));
    click("one", 1, ImGuiMod_None);
    click("two", 0, ImGuiMod_Ctrl);
    // A click on one of several leaves only that one.
    click("one of them", 0, ImGuiMod_None);
    CHECK(selected({0}));
    // What another panel selected is where a range begins.
    editor.state.selection = model::select_actor(all[4]);
    click("from elsewhere", 3, ImGuiMod_Shift);
    CHECK(selected({4, 3}));

    click("two", 1, ImGuiMod_None);
    click("three", 2, ImGuiMod_Ctrl);
    CHECK(editor.run(
        "delete",
        [](ImGuiTestContext *const context)
        {
            context->KeyPress(ImGuiKey_Delete);
            context->Yield(2);
        }));
    CHECK(active_scene(editor).actors.size() == 3);
    CHECK(editor.state.history.undo_label() == "Remove Actors");
    REQUIRE(model::undo(editor.state));
    CHECK(active_scene(editor).actors.size() == 5);
    CHECK(selected({1, 2}));
    // A name belongs to one.
    CHECK_FALSE(panels::can_rename_selected(editor.state));
    // The menu of a selected row is for all of them, and that of another row for that one.
    const auto delete_in_menu{[&](const u32 index)
                              {
                                  CHECK(editor.run(
                                      "menu",
                                      [&](ImGuiTestContext *const context)
                                      {
                                          context->Yield(3);
                                          context->ItemClick(tree_row(all[index]).c_str(), ImGuiMouseButton_Right);
                                          context->Yield(2);
                                          context->ItemClick("//$FOCUSED/Delete");
                                          context->Yield(3);
                                      }));
                              }};
    delete_in_menu(3);
    CHECK(active_scene(editor).actors.size() == 4);
    CHECK(model::find_actor(active_scene(editor), all[3]) == nullptr);
    REQUIRE(model::undo(editor.state));
    editor.state.selection = model::select_actors(std::vector{all[1], all[2]});
    delete_in_menu(1);
    CHECK(active_scene(editor).actors.size() == 3);
}

TEST_CASE("copies: the keys duplicate, copy, cut and paste what is selected")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    const model::Guid other{model::add_actor(editor.state, model::make_actor("actor::Actor")).value_or(model::Guid{})};
    const std::vector both{light, other};
    // What was copied is on the clipboard of one run only.
    const auto press{[&](const std::vector<ImGuiKeyChord> &keys, const char *const clipboard = nullptr)
                     {
                         CHECK(editor.run(
                             "keys",
                             [&](ImGuiTestContext *const context)
                             {
                                 if (clipboard != nullptr)
                                 {
                                     ImGui::SetClipboardText(clipboard);
                                 }
                                 context->Yield(3);
                                 for (const ImGuiKeyChord key : keys)
                                 {
                                     context->KeyPress(ImGuiMod_Ctrl | key);
                                     context->Yield(3);
                                 }
                             }));
                     }};
    const auto count{[&] { return active_scene(editor).actors.size(); }};
    const auto label{[&] { return editor.state.history.undo_label(); }};

    editor.state.selection = model::select_actors(both);
    press({ImGuiKey_D});
    CHECK(count() == 4);
    CHECK(label() == "Duplicate Actors");
    CHECK(
        model::selected_actors(editor.state.selection) ==
        std::vector{active_scene(editor).actors.at(2).guid, active_scene(editor).actors.at(3).guid});
    REQUIRE(model::undo(editor.state));

    press({ImGuiKey_C});
    CHECK(count() == 2);
    press({ImGuiKey_C, ImGuiKey_V, ImGuiKey_V});
    CHECK(count() == 6);
    CHECK(label() == "Paste Actors");
    REQUIRE(model::undo(editor.state));
    REQUIRE(model::undo(editor.state));

    // Duplicate leaves the clipboard alone.
    editor.state.selection = model::select_actor(light);
    press({ImGuiKey_C, ImGuiKey_D, ImGuiKey_D, ImGuiKey_V});
    CHECK(count() == 5);
    CHECK(
        active_scene(editor).actors.back().parts.at(0).class_name ==
        model::find_actor(active_scene(editor), light)->parts.at(0).class_name);
    for (u32 i{0}; i < 3; ++i)
    {
        REQUIRE(model::undo(editor.state));
    }

    editor.state.selection = model::select_actor(other);
    press({ImGuiKey_X});
    CHECK(count() == 1);
    CHECK(label() == "Cut Actor");
    REQUIRE(model::undo(editor.state));
    press({ImGuiKey_X, ImGuiKey_V});
    CHECK(count() == 2);
    CHECK(label() == "Paste Actor");
    CHECK(editor.state.problem.empty());

    // Text of another program.
    const u64 version_before{editor.state.history.version()};
    press({ImGuiKey_V}, "Hello");
    CHECK(count() == 2);
    CHECK(editor.state.history.version() == version_before);
    CHECK_FALSE(editor.state.problem.empty());
}

TEST_CASE("copies: while a name is typed the keys belong to the text")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    editor.state.selection = model::select_actor(light);
    const u64 version_before{editor.state.history.version()};
    std::string copied;
    CHECK(editor.run(
        "typing",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->KeyPress(ImGuiKey_F2);
            context->Yield(3);
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_A);
            context->KeyCharsReplace("Sun");
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_D);
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_A);
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_C);
            context->Yield(2);
            copied = ImGui::GetClipboardText();
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_X);
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_V);
            context->KeyPress(ImGuiMod_Ctrl | ImGuiKey_V);
            context->Yield(2);
            context->KeyPress(ImGuiKey_Enter);
            context->Yield(3);
        }));
    CHECK(copied == "Sun");
    REQUIRE(active_scene(editor).actors.size() == 1);
    CHECK(active_scene(editor).actors[0].name == "SunSun");
    CHECK(editor.state.history.version() != version_before);
    CHECK(editor.state.history.undo_label() == "Rename Actor");
}

TEST_CASE("copies: the menus do the same, and the outliner's is for the actor under the mouse")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    const model::Guid a{model::add_actor(editor.state, model::make_actor("actor::Actor")).value_or(model::Guid{})};
    const model::Guid b{model::add_actor(editor.state, model::make_actor("actor::Actor")).value_or(model::Guid{})};
    const auto choose{[](ImGuiTestContext *const context, const std::string &row, const char *const item)
                      {
                          context->Yield(3);
                          context->ItemClick(row.c_str(), ImGuiMouseButton_Right);
                          context->Yield(2);
                          context->ItemClick((std::string{"//$FOCUSED/"} + item).c_str());
                          context->Yield(3);
                      }};
    const auto count{[&] { return active_scene(editor).actors.size(); }};
    const std::string scene_row{"//###Outliner/**/###Scenes\\/Main.scene"};

    CHECK(editor.run(
        "main menu",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            editor.state.selection = model::select_actors(std::vector{a, b});
            context->MenuClick("//##MainMenuBar/Edit/###Duplicate");
            context->Yield(3);
            CHECK(count() == 5);
            context->MenuClick("//##MainMenuBar/Edit/###Cut");
            context->Yield(3);
            CHECK(count() == 3);
            context->MenuClick("//##MainMenuBar/Edit/###Paste");
            context->Yield(3);
            CHECK(count() == 5);
            context->MenuClick("//##MainMenuBar/Edit/###Copy");
            context->Yield(3);
            CHECK(count() == 5);
        }));
    REQUIRE(model::undo(editor.state));
    REQUIRE(model::undo(editor.state));
    REQUIRE(model::undo(editor.state));
    REQUIRE(count() == 3);

    CHECK(editor.run(
        "outliner",
        [&](ImGuiTestContext *const context)
        {
            editor.state.selection = model::select_actors(std::vector{a, b});
            choose(context, tree_row(light), "Duplicate"); // another one than those that are selected
            CHECK(count() == 4);
            editor.state.selection = model::select_actors(std::vector{a, b});
            choose(context, tree_row(a), "Duplicate"); // one of them
            CHECK(count() == 6);
            choose(context, tree_row(light), "Copy");
            CHECK(editor.state.selection == model::select_actor(light));
            choose(context, scene_row, "Paste");
            CHECK(count() == 7);
            editor.state.selection = model::select_actors(std::vector{a, b});
            choose(context, tree_row(b), "Cut");
            CHECK(count() == 5);
            choose(context, tree_row(light), "Paste");
            CHECK(count() == 7);
        }));
    CHECK(editor.state.problem.empty());
}

TEST_CASE("copies: only for actors, in a scene that is open, and not while a prefab is edited")
{
    Editor editor{};
    const auto is_enabled{[&](const std::string_view name)
                          {
                              for (const panels::MenuItem &item : panels::menu_items_of("Edit"))
                              {
                                  if (panels::item_name(item) == name)
                                  {
                                      return item.is_enabled == nullptr || item.is_enabled(editor.state);
                                  }
                              }
                              FAIL("no such item");
                              return false;
                          }};
    const auto check{[&](const bool can_copy, const bool can_paste)
                     {
                         CHECK(is_enabled("Cut") == can_copy);
                         CHECK(is_enabled("Copy") == can_copy);
                         CHECK(is_enabled("Duplicate") == can_copy);
                         CHECK(is_enabled("Paste") == can_paste);
                     }};
    check(false, false);
    const ProjectFolder folder{};
    const model::Guid light{open_scene(editor, folder.path() / "Ship.primal")};
    check(false, true);
    editor.state.selection = model::select_actor(light);
    check(true, true);
    editor.state.selection = model::select_part(light, active_scene(editor).actors[0].parts[0].guid);
    check(false, true);
    editor.state.selection = model::select_scene("Scenes/Main.scene");
    check(false, true);
    const auto prefab{model::save_as_prefab(editor.state, light)};
    REQUIRE(prefab.has_value());
    REQUIRE(model::open_prefab(editor.state, *prefab).has_value());
    editor.state.selection = model::select_actor(active_scene(editor).actors.at(0).guid);
    check(false, false);
    model::close_prefab(editor.state);
    REQUIRE(editor.state.project.has_value());
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): required above
    editor.state.project->scenes[0].problem = model::FileError::bad_data;
    editor.state.selection = model::select_actor(light);
    check(false, false);
}

TEST_CASE("outliner: a drag of a selected actor takes all of them along, and of another only that one")
{
    Editor editor{};
    const model::Guid light{open_scene(editor)};
    const auto add{
        [&] { return model::add_actor(editor.state, model::make_actor("actor::Actor")).value_or(model::Guid{}); }};
    const model::Guid a{add()};
    const model::Guid b{add()};
    const model::Guid target{add()};
    editor.state.selection = model::select_actors(std::vector{a, b});
    const auto drag{[&](const model::Guid &from, const std::string &to)
                    {
                        CHECK(editor.run(
                            "drag",
                            [&](ImGuiTestContext *const context)
                            {
                                context->Yield(3);
                                context->ItemDragAndDrop(tree_row(from).c_str(), to.c_str());
                                context->Yield(3);
                            }));
                    }};
    const auto parent{[&](const model::Guid &guid)
                      { return model::find_actor(active_scene(editor), guid)->attached_to; }};
    const model::Guid root{model::find_actor(active_scene(editor), target)->parts[0].guid};
    drag(a, tree_row(target));
    CHECK(parent(a) == root);
    CHECK(parent(b) == root);
    CHECK(editor.state.selection == model::select_actors(std::vector{a, b}));
    CHECK(editor.state.history.undo_label() == "Attach Actors");
    drag(light, tree_row(target));
    CHECK(parent(light) == root);
    CHECK(editor.state.selection == model::select_actor(light));
    editor.state.selection = model::select_actors(std::vector{a, b});
    drag(b, "//###Outliner/**/###Scenes\\/Main.scene");
    CHECK_FALSE(parent(a).is_valid());
    CHECK_FALSE(parent(b).is_valid());
    CHECK(parent(light) == root);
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

TEST_CASE("details of several: a value goes to all of them in one step, and the others stay")
{
    Editor editor{};
    open_scene(editor);
    model::EditorState &state{editor.state};
    const auto add{
        [&](const char *const class_name, const model::Transform &transform, const char *const speed)
        {
            const model::Guid guid{model::add_actor(state, model::make_actor(class_name)).value_or(model::Guid{})};
            const model::Guid root{model::find_actor(active_scene(editor), guid)->parts.at(0).guid};
            REQUIRE(model::set_transform(state, root, transform).has_value());
            REQUIRE(model::set_field(state, {.object = guid}, "speed", speed).has_value());
            REQUIRE(model::add_behavior(state, guid, "EditTestSwing").has_value());
            model::end_merge(state);
            return guid;
        }};
    const model::Guid a{add("EditTestCrane", {.position = {.x = 1.f, .y = 2.f, .z = 3.f}}, "1.0")};
    const model::Guid b{add("EditTestCrane", {.position = {.x = 5.f, .y = 6.f, .z = 3.f}}, "2.0")};
    REQUIRE(model::set_actor_enabled(state, a, false).has_value());
    state.selection = model::select_actors(std::vector{a, b});
    const auto actor{
        [&](const model::Guid &guid) -> const model::Actor &
        { return *model::find_actor(active_scene(editor), guid); }};
    const auto position{[&](const model::Guid &guid) { return actor(guid).parts.at(0).transform.position; }};
    const auto speed{
        [&](const model::Guid &guid) -> std::string
        {
            const std::string *const value{model::find_value(actor(guid).fields, "speed")};
            return value != nullptr ? *value : "none";
        }};
    // One step, which it undoes at the end.
    const auto check_edit{[&](const std::string_view label,
                              const std::function<void(ImGuiTestContext *)> &edit,
                              const std::function<void()> &check)
                          {
                              CAPTURE(label);
                              const model::Scene before{active_scene(editor)};
                              const u64 version_before{state.history.version()};
                              CHECK(editor.run(
                                  "edit",
                                  [&](ImGuiTestContext *const context)
                                  {
                                      context->Yield(3);
                                      edit(context);
                                      context->Yield(3);
                                  }));
                              CHECK(state.history.undo_label() == label);
                              CHECK(state.problem.empty());
                              check();
                              REQUIRE(model::undo(state));
                              CHECK(state.history.version() == version_before);
                              CHECK(active_scene(editor) == before);
                              CHECK(state.selection == model::select_actors(std::vector{a, b}));
                          }};
    const auto axis{[](const char *const row, const u32 index)
                    { return details(std::string{row} + "/$$" + std::to_string(index) + "/##axis"); }};

    // Y differs, X stays as it is in each.
    check_edit(
        "Transform",
        [&](ImGuiTestContext *const context) { context->ItemInputValue(axis("##Position", 1).c_str(), 9.f); },
        [&]
        {
            CHECK(position(a).x == 1.f);
            CHECK(position(a).y == 9.f);
            CHECK(position(b).x == 5.f);
            CHECK(position(b).y == 9.f);
            CHECK(position(b).z == 3.f);
        });
    // The value that the last one has already.
    check_edit(
        "Transform",
        [&](ImGuiTestContext *const context) { context->ItemInputValue(axis("##Position", 0).c_str(), 5.f); },
        [&]
        {
            CHECK(position(a).x == 5.f);
            CHECK(position(a).y == 2.f);
        });
    check_edit(
        "Transform",
        [&](ImGuiTestContext *const context)
        { context->ItemDragWithDelta(axis("##Position", 0).c_str(), {100.f, 0.f}); },
        [&]
        {
            CHECK(position(b).x > 5.f);
            CHECK(position(a).x == position(b).x);
            CHECK(position(a).y == 2.f);
        });
    check_edit(
        "Set speed",
        [](ImGuiTestContext *const context) { context->ItemInputValue(details("##speed").c_str(), 2.f); },
        [&]
        {
            CHECK(speed(a) == "2.0");
            CHECK(speed(b) == "2.0");
        });
    check_edit(
        "Reset speed",
        [](ImGuiTestContext *const context) { context->ItemClick(details("Speed/" ICON_LC_UNDO_2 "##reset").c_str()); },
        [&]
        {
            CHECK(speed(a) == "none");
            CHECK(speed(b) == "none");
        });
    check_edit(
        "Set steps",
        [](ImGuiTestContext *const context) { context->ItemInputValue(details("##steps").c_str(), 12); },
        [&]
        {
            CHECK(*model::find_value(actor(a).behaviors.at(0).fields, "steps") == "12");
            CHECK(*model::find_value(actor(b).behaviors.at(0).fields, "steps") == "12");
        });
    // One is on, the other off.
    check_edit(
        "Enable Actors",
        [](ImGuiTestContext *const context) { context->ItemClick(details("##enabled").c_str()); },
        [&]
        {
            CHECK(actor(a).is_enabled);
            CHECK(actor(b).is_enabled);
        });

    // What is typed goes to those it was typed for.
    CHECK(editor.run(
        "select another while typing",
        [&](ImGuiTestContext *const context)
        {
            context->ItemDoubleClick(axis("##Position", 2).c_str());
            context->KeyCharsReplace("8");
            context->ItemClick(tree_row(b).c_str());
            context->Yield(3);
        }));
    CHECK(state.selection == model::select_actor(b));
    CHECK(position(a).z == 8.f);
    CHECK(position(b).z == 8.f);
}

TEST_CASE("details of several: lists change by element, and those of different lengths not at all")
{
    Editor editor{};
    open_scene(editor);
    model::EditorState &state{editor.state};
    const auto add{[&](const char *const route)
                   {
                       const model::Guid guid{
                           model::add_actor(state, model::make_actor("EditTestTallCrane")).value_or(model::Guid{})};
                       REQUIRE(model::set_field(state, {.object = guid}, "route", route).has_value());
                       model::end_merge(state);
                       return guid;
                   }};
    const model::Guid a{add("[[1.0,2.0],[3.0,4.0]]")};
    const model::Guid b{add("[[1.0,5.0],[3.0,6.0]]")};
    const model::Guid longer{add("[[1.0,5.0],[3.0,6.0],[7.0,8.0]]")};
    const auto route{[&](const model::Guid &guid)
                     { return *model::find_value(model::find_actor(active_scene(editor), guid)->fields, "route"); }};
    const std::string add_button{details(ICON_LC_PLUS "##add route")};
    state.selection = model::select_actors(std::vector{a, b});
    CHECK(editor.run(
        "edit",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemInputValue(details("##route 0/$$0/##axis").c_str(), 9.f);
            context->ItemInputValue(details("##route 1/$$1/##axis").c_str(), 6.f); // as the last one has it
            context->ItemClick(add_button.c_str());
            context->Yield(2);
        }));
    CHECK(route(a) == "[[9.0, 2.0], [3.0, 6.0], [0, 0]]");
    CHECK(route(b) == "[[9.0, 5.0], [3.0, 6.0], [0, 0]]");
    CHECK(editor.run(
        "remove",
        [&](ImGuiTestContext *const context)
        {
            context->ItemClick(details(ICON_LC_MINUS "##remove route").c_str());
            context->Yield(2);
        }));
    CHECK(route(a) == "[[9.0, 2.0], [3.0, 6.0]]");
    state.selection = model::select_actors(std::vector{a, longer});
    CHECK(editor.run(
        "different lengths",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            CHECK_FALSE(context->ItemExists(add_button.c_str()));
        }));
}

TEST_CASE("details of several: each one's own defaults and places")
{
    Editor editor{};
    open_scene(editor);
    model::EditorState &state{editor.state};
    const auto add{[&](const std::vector<model::Behavior> &behaviors)
                   {
                       model::Actor actor{model::make_actor("EditTestCrane")};
                       actor.behaviors = behaviors;
                       return model::add_actor(state, std::move(actor)).value_or(model::Guid{});
                   }};
    const model::Guid a{add({{.class_name = "EditTestSwing", .fields = {}}})};
    // Its Swing is the second behavior.
    const model::Guid b{
        add({{.class_name = "game::Gone", .fields = {}}, {.class_name = "EditTestSwing", .fields = {}}})};
    const model::Guid c{add({})};
    const auto actor{
        [&](const model::Guid &guid) -> const model::Actor &
        { return *model::find_actor(active_scene(editor), guid); }};
    state.selection = model::select_actors(std::vector{b, a});
    CHECK(editor.run(
        "a behavior",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemInputValue(details("##steps").c_str(), 12);
            context->Yield(2);
        }));
    CHECK(state.problem.empty());
    CHECK(actor(a).behaviors.at(0).fields.size() == 1);
    CHECK(actor(b).behaviors.at(1).fields.size() == 1);
    CHECK(actor(b).behaviors.at(0).fields.empty());

    // Only one of them has a value of its own, and not the last one.
    REQUIRE(model::set_field(state, {.object = b}, "speed", "1.0").has_value());
    model::end_merge(state);
    CHECK(editor.run(
        "reset",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            context->ItemClick(details("Speed/" ICON_LC_UNDO_2 "##reset").c_str());
            context->Yield(2);
        }));
    CHECK(actor(b).fields.empty());

    // What is typed isn't for one that is added to the selection meanwhile.
    CHECK(editor.run(
        "add another while typing",
        [&](ImGuiTestContext *const context)
        {
            context->ItemDoubleClick(details("##Position/$$2/##axis").c_str());
            context->KeyCharsReplace("8");
            context->KeyDown(ImGuiMod_Ctrl);
            context->ItemClick(tree_row(c).c_str());
            context->KeyUp(ImGuiMod_Ctrl);
            context->Yield(3);
        }));
    CHECK(state.selection == model::select_actors(std::vector{b, a, c}));
    CHECK(actor(a).parts.at(0).transform.position.z == 8.f);
    CHECK(actor(b).parts.at(0).transform.position.z == 8.f);
    CHECK(actor(c).parts.at(0).transform.position.z == 0.f);

    // A component that no class adds has its type's defaults.
    REQUIRE(model::add_component(state, actor(a).parts.at(0).guid, "render::PointLight").has_value());
    REQUIRE(model::add_component(state, actor(b).parts.at(0).guid, "render::PointLight").has_value());
    const std::vector<model::Field> *const defaults{model::component_defaults("render::PointLight")};
    REQUIRE(defaults != nullptr);
    const std::string intensity{*model::find_value(*defaults, "intensity")};
    REQUIRE(intensity != "0.0");
    state.selection = model::select_actors(std::vector{b, a});
    const u64 version_before{state.history.version()};
    CHECK(editor.run(
        "the default",
        [&](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemInputValue(details("##intensity").c_str(), intensity.c_str());
            context->Yield(2);
        }));
    CHECK(state.history.version() == version_before);
}

TEST_CASE("details of several: only what all of them have is there")
{
    Editor editor{};
    const model::Guid sun{open_scene(editor)};
    model::EditorState &state{editor.state};
    const model::Guid crane{model::add_actor(state, model::make_actor("EditTestCrane")).value_or(model::Guid{})};
    const model::Guid lamp{
        model::add_actor(state, model::make_actor_of_part("actor::DirectionalLightPart")).value_or(model::Guid{})};
    const auto is_there{[&](const char *const item)
                        {
                            bool found{false};
                            CHECK(editor.run(
                                "look",
                                [&](ImGuiTestContext *const context)
                                {
                                    context->Yield(3);
                                    found = context->ItemExists(details(item).c_str());
                                }));
                            return found;
                        }};
    state.selection = model::select_actors(std::vector{sun, lamp});
    CHECK(is_there("##intensity"));
    CHECK_FALSE(is_there("##name")); // a name belongs to one
    state.selection = model::select_actors(std::vector{sun, lamp, crane});
    CHECK(is_there("##enabled"));
    CHECK_FALSE(is_there("##intensity"));
    CHECK_FALSE(is_there("##speed"));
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
    std::vector<model::Guid> several;
    for (const model::Actor &actor : active_scene(editor).actors)
    {
        several.push_back(actor.guid);
        selections.push_back(model::select_actors(several));
        selections.push_back(model::select_actors(std::vector{unknown.guid, actor.guid}));
    }
    // Two of a kind show every field of it.
    std::vector<model::Guid> copies;
    for (const std::string &name : model::part_classes())
    {
        copies.push_back(model::add_actor(state, model::make_actor_of_part(name)).value_or(model::Guid{}));
        const std::vector<model::Actor> &actors{active_scene(editor).actors};
        const auto first{std::ranges::find(actors, name, [](const model::Actor &a) { return a.parts[0].class_name; })};
        selections.push_back(model::select_actors(std::vector{first->guid, copies.back()}));
    }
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

constexpr const char *save_prefab_button{"//###Viewport/view 0/" ICON_LC_SAVE " Save Prefab"};
constexpr const char *close_prefab_button{"//###Viewport/view 0/" ICON_LC_X " Close"};

TEST_CASE("prefabs: made from an actor, placed, changed on one copy, and edited for all")
{
    PrefabEditor editor{};
    model::EditorState &state{editor.state};
    editor.click(details(ICON_LC_PACKAGE " Save as Prefab"));
    REQUIRE(editor.prefabs().size() == 1);
    CHECK(model::find_actor(active_scene(editor), editor.crane)->prefab == editor.prefabs()[0].guid);

    state.viewport.views[3].camera.focus = {.x = 3.f};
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
    CHECK(state.viewport.views[3].camera.focus.x == 3.f);
    CHECK(editor.speed_of(copy) == "9.0");
    CHECK(editor.speed_of(editor.crane) == "none");
    CHECK(*model::find_value(editor.prefabs()[0].actor.fields, "speed") == "1.0");
}

TEST_CASE("prefabs: the bar of the edited prefab is in the maximized view")
{
    PrefabEditor editor{};
    editor.click(details(ICON_LC_PACKAGE " Save as Prefab"));
    editor.click(details(ICON_LC_PACKAGE_OPEN " Edit Prefab"));
    REQUIRE(model::opened_prefab(editor.state) != nullptr);
    editor.state.viewport.layout.maximized = 3;
    editor.click("//###Viewport/view 3/" ICON_LC_X " Close");
    CHECK(model::opened_prefab(editor.state) == nullptr);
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

TEST_CASE("prefabs: Details of several instances starts from what each prefab has")
{
    PrefabEditor editor{};
    editor.save_as_prefab(); // its speed is 4
    const model::Guid plain{model::add_actor(editor.state, model::make_actor("EditTestCrane")).value_or(model::Guid{})};
    const model::Guid copy{model::add_instance(editor.state, editor.prefab, {.x = 5.f}).value_or(model::Guid{})};
    REQUIRE(copy.is_valid());
    editor.state.selection = model::select_actors(std::vector{plain, copy, editor.crane});
    // The plain crane has the class's 2.5, so 4 is an edit.
    CHECK(editor.run(
        "type",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemInputValue(details("##speed").c_str(), 4.f);
            context->Yield(2);
        }));
    CHECK(editor.speed_of(plain) == "4.0");
    CHECK(editor.speed_of(copy) == "4.0");
    editor.click(details("Speed/" ICON_LC_UNDO_2 "##reset"));
    CHECK(editor.speed_of(plain) == "none");
    // Now only the instances: they agree on the prefab's value, so it is no edit.
    editor.state.selection = model::select_actors(std::vector{copy, editor.crane});
    const u64 version_before{editor.state.history.version()};
    CHECK(editor.run(
        "same",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemInputValue(details("##speed").c_str(), 4.f);
            context->Yield(2);
        }));
    CHECK(editor.state.history.version() == version_before);
}

TEST_CASE("details of several: a component's value, a color as a whole, and an instance's components stay")
{
    PrefabEditor editor{};
    model::EditorState &state{editor.state};
    const auto light{
        [&](const char *const intensity, const char *const color)
        {
            const model::Guid guid{
                model::add_actor(state, model::make_actor_of_part("actor::PointLightPart")).value_or(model::Guid{})};
            const model::FieldOwner owner{
                .object = model::find_actor(active_scene(editor), guid)->parts.at(0).guid,
                .behavior = {},
                .component = "render::PointLight"};
            REQUIRE(model::set_field(state, owner, "intensity", intensity).has_value());
            REQUIRE(model::set_field(state, owner, "color", color).has_value());
            model::end_merge(state);
            return guid;
        }};
    const model::Guid a{light("1.0", "[0.1,0.2,0.3]")};
    const model::Guid b{light("2.0", "[0.4,0.5,0.6]")};
    const auto value{
        [&](const model::Guid &guid, const char *const name) -> std::string
        {
            const model::Part &root{model::find_actor(active_scene(editor), guid)->parts.at(0)};
            return *model::find_value(root.components.at(0).fields, name);
        }};
    state.selection = model::select_actors(std::vector{a, b});
    CHECK(editor.run(
        "type",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemInputValue(details("##intensity").c_str(), 3.f);
            context->ItemInputValue(details("##color/##X").c_str(), 0.9f);
            context->Yield(2);
        }));
    CHECK(value(a, "intensity") == "3.0");
    CHECK(value(b, "intensity") == "3.0");
    CHECK(value(a, "color") == value(b, "color"));
    CHECK(value(b, "color") == "[0.9, 0.5, 0.6]");
    CHECK(state.problem.empty());

    // Of an instance only the prefab can change it.
    state.selection = model::select_actor(a);
    const model::Guid prefab{model::save_as_prefab(state, a).value_or(model::Guid{})};
    REQUIRE(prefab.is_valid());
    state.selection = model::select_actors(std::vector{a, b});
    const u64 version_before{state.history.version()};
    CHECK(editor.run(
        "disabled",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            const ImGuiTestItemInfo info{context->ItemInfo(details("##intensity").c_str())};
            CHECK((info.ItemFlags & ImGuiItemFlags_Disabled) != 0);
        }));
    CHECK(state.history.version() == version_before);
    // Nothing of the prefab's is marked as set on them.
    const model::Guid copy{model::add_instance(state, prefab, {}).value_or(model::Guid{})};
    state.selection = model::select_actors(std::vector{a, copy});
    CHECK(editor.run(
        "not marked",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            CHECK(context->ItemExists(details("##intensity").c_str()));
            CHECK_FALSE(context->ItemExists(details("Intensity/" ICON_LC_UNDO_2 "##reset").c_str()));
        }));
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
                // With the first one too, unless it is that one.
                std::vector<model::Selection> selections{
                    model::select_actor(actor.guid),
                    model::select_actors(
                        actor.guid == actors[0].guid ? std::vector{actor.guid}
                                                     : std::vector{actors[0].guid, actor.guid})};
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

// The editor with an open project in a folder of its own, and pictures to import.
struct ImportingEditor
{
    ImportingEditor()
    {
        std::filesystem::create_directories(folder.path() / "Content");
        editor.state.project = model::Project{.name = "Ship", .file = folder.path() / "Ship.primal"};
    }

    auto open(const u32 count) -> void
    {
        model::open_import(editor.state, write_pictures(folder.path() / "Art", count));
        REQUIRE(editor.state.import.window.rows.size() == count);
    }
    auto finish() -> void
    {
        model::finish_imports(editor.state);
        model::finish_asset_scan(editor.state);
    }
    [[nodiscard]] auto assets() const -> std::vector<std::string>
    {
        std::vector<std::string> paths;
        for (const model::LibraryAsset &asset : editor.state.assets.library.assets())
        {
            paths.push_back(asset.path);
        }
        return paths;
    }

    const ProjectFolder folder;
    Editor editor;
};

TEST_CASE("editor: the assets are a tab behind the log")
{
    Editor editor{};
    CHECK(editor.run("start", [](ImGuiTestContext *const context) { context->Yield(3); }));
    CHECK(window("Assets")->DockId == window("Log")->DockId);
    CHECK(window("Log")->DockTabIsVisible);
    CHECK_FALSE(window("Assets")->DockTabIsVisible);
}

TEST_CASE("import window: settings change the selected files, Import makes the assets")
{
    ImportingEditor importing;
    Editor &editor{importing.editor};
    importing.open(3);
    auto &rows{editor.state.import.window.rows};
    CHECK(editor.run(
        "choose",
        [&rows](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->SetRef("//Import");
            const auto row{[&rows](const size_t index)
                           { return "**/row " + std::to_string(rows[index].id) + "/##row"; }};
            context->ItemClick(row(0).c_str());
            context->KeyDown(ImGuiMod_Ctrl);
            context->ItemClick(row(2).c_str());
            context->KeyUp(ImGuiMod_Ctrl);
            context->ItemClick("**/##Normal map");
            context->ItemClick("**/##Color space");
            context->ItemClick("//$FOCUSED/$$2/Linear");
        }));
    CHECK(rows[0].is_selected);
    CHECK_FALSE(rows[1].is_selected);
    CHECK(rows[2].is_selected);
    CHECK(rows[0].texture.is_normal_map);
    CHECK_FALSE(rows[1].texture.is_normal_map);
    CHECK(rows[2].texture.is_normal_map);
    CHECK(rows[2].texture.color_space == tools::ColorSpace::linear);
    CHECK(editor.run(
        "import",
        [&rows](ImGuiTestContext *const context)
        {
            context->SetRef("//Import");
            context->ItemClick(("**/row " + std::to_string(rows[1].id) + "/##row").c_str());
            context->ItemClick("Remove");
            context->ItemClick("Import");
            context->Yield(2);
        }));
    CHECK_FALSE(editor.state.import.window.is_open);
    importing.finish();
    CHECK(importing.assets() == std::vector<std::string>{"0.asset", "2.asset"});
}

TEST_CASE("import window: existing assets are replaced only after the question")
{
    ImportingEditor importing;
    Editor &editor{importing.editor};
    importing.open(1);
    REQUIRE(model::start_import(editor.state, false));
    importing.finish();
    importing.open(1);
    const auto time_of{[&] { return editor.state.assets.library.assets()[0].time; }};
    const auto before{time_of()};
    CHECK(editor.run(
        "cancel",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemClick("//Import/Import");
            context->ItemClick("//Replace assets?/Cancel");
            context->Yield(2);
        }));
    CHECK(editor.state.import.window.is_open);
    CHECK_FALSE(editor.state.import.window.asks_to_replace);
    importing.finish();
    CHECK(time_of() == before);
    CHECK(editor.run(
        "replace",
        [](ImGuiTestContext *const context)
        {
            context->ItemClick("//Import/Import");
            context->ItemClick("//Replace assets?/Replace");
            context->Yield(2);
        }));
    CHECK_FALSE(editor.state.import.window.is_open);
    importing.finish();
    CHECK(time_of() != before);
}

TEST_CASE("import window: an image dropped on another makes one texture of both")
{
    ImportingEditor importing;
    Editor &editor{importing.editor};
    importing.open(3);
    auto &rows{editor.state.import.window.rows};
    CHECK(editor.run(
        "drop",
        [&rows](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->SetRef("//Import");
            const auto row{[&rows](const size_t index)
                           { return "**/row " + std::to_string(rows[index].id) + "/##row"; }};
            context->ItemDragAndDrop(row(2).c_str(), row(0).c_str());
            context->Yield(2);
            context->ItemDragAndDrop(row(1).c_str(), row(0).c_str());
            context->Yield(2);
        }));
    REQUIRE(rows.size() == 1);
    REQUIRE(rows[0].sources.size() == 3);
    CHECK(rows[0].sources[1].filename() == "2.bmp");
    const auto button{[&](const char *const icon, const char *const name, const u32 source)
                      {
                          return "**/" + std::string{icon} + "##" + name + " " + std::to_string(rows[0].id) + " " +
                                 std::to_string(source);
                      }};
    CHECK(editor.run(
        "buttons",
        [&](ImGuiTestContext *const context)
        {
            context->SetRef("//Import");
            context->ItemClick(button(ICON_LC_ARROW_DOWN, "Move down", 1).c_str());
            context->ItemClick(button(ICON_LC_UNGROUP, "Ungroup", 2).c_str());
            context->ItemClick(button(ICON_LC_X, "Remove", 1).c_str());
            context->Yield(2);
        }));
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].sources.size() == 1);
    CHECK(rows[0].sources[0].filename() == "0.bmp");
    CHECK(rows[1].sources[0].filename() == "2.bmp");
    CHECK(editor.run("cancel", [](ImGuiTestContext *const context) { context->ItemClick("//Import/Cancel"); }));
    CHECK_FALSE(editor.state.import.window.is_open);
}

TEST_CASE("import window: what a dialog chose is for the project that it was opened in")
{
    ImportingEditor importing;
    Editor &editor{importing.editor};
    const auto files{write_pictures(importing.folder.path() / "Art", 1)};
    const auto frame{[&] { return editor.run("frame", [](ImGuiTestContext *const context) { context->Yield(2); }); }};
    editor.state.import.choice = model::ImportChoice{.project = "other.primal", .paths = files};
    CHECK(frame());
    CHECK_FALSE(editor.state.import.window.is_open);
    CHECK_FALSE(editor.state.import.choice);
    const std::filesystem::path project{importing.folder.path() / "Ship.primal"};
    editor.state.import.choice = model::ImportChoice{.project = project, .paths = files};
    CHECK(frame());
    REQUIRE(editor.state.import.window.is_open);
    editor.state.import.choice = model::ImportChoice{
        .type = model::ImportChoice::Type::folder,
        .project = project,
        .paths = {importing.folder.path() / "Content" / "Walls"}};
    CHECK(frame());
    const model::ImportRow &row{editor.state.import.window.rows[0]};
    CHECK(row.folder == "Walls");
    editor.state.import.choice = model::ImportChoice{
        .type = model::ImportChoice::Type::source, .project = project, .paths = {"gone.png"}, .row = row.id};
    CHECK(frame());
    CHECK(row.sources[0] == "gone.png");
    CHECK(row.state == model::RowState::refused);
    // It waits behind the browser and comes back.
    const ImGuiWindow *const import_window{ImGui::FindWindowByName("Import")};
    REQUIRE(import_window != nullptr);
    CHECK(import_window->WasActive);
    model::show_browser(editor.state, model::BrowserTab::open);
    CHECK(frame());
    CHECK(editor.state.import.window.is_open);
    CHECK_FALSE(import_window->WasActive);
    editor.state.browser.is_shown = false;
    CHECK(editor.run(
        "cancel",
        [](ImGuiTestContext *const context)
        {
            context->Yield(2);
            context->ItemClick("//Import/Cancel");
        }));
    CHECK_FALSE(editor.state.import.window.is_open);
}

TEST_CASE("assets panel: an asset is imported again with its settings")
{
    ImportingEditor importing;
    Editor &editor{importing.editor};
    importing.open(2);
    editor.state.import.window.rows[1].texture.mip_levels = 3;
    REQUIRE(model::start_import(editor.state, false));
    importing.finish();
    CHECK(editor.run(
        "re-import",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemClick("//###Log/#TAB");
            context->WindowFocus("//###Assets");
            context->SetRef("//###Assets");
            context->ItemClick("**/1.asset/##row");
            context->ItemClick(ICON_LC_ROTATE_CW " Re-import...");
            context->Yield(2);
        }));
    CHECK(editor.state.assets.selected == "1.asset");
    REQUIRE(editor.state.import.window.rows.size() == 1);
    CHECK(editor.state.import.window.rows[0].texture.mip_levels == 3);
    CHECK(editor.run(
        "menu",
        [](ImGuiTestContext *const context)
        {
            context->ItemClick("//Import/Cancel");
            context->SetRef("//###Assets");
            context->ItemClick("**/0.asset/##row", ImGuiMouseButton_Right);
            context->ItemClick("//$FOCUSED/Re-import...");
            context->Yield(2);
        }));
    REQUIRE(editor.state.import.window.rows.size() == 1);
    CHECK(editor.state.import.window.rows[0].texture.mip_levels == 0);
}

TEST_CASE("details: the mesh of several parts is chosen from a list, and taken away")
{
    ImportingEditor importing;
    Editor &editor{importing.editor};
    model::EditorState &state{editor.state};
    // The list reads only what the files say about themselves.
    const auto write{
        [&](const char *const name, const model::AssetKind kind)
        {
            const model::Guid guid{model::new_guid()};
            const std::vector<u8> data(8, 0);
            REQUIRE(
                model::write_asset(importing.folder.path() / "Content" / name, {.guid = guid, .kind = kind}, data)
                    .has_value());
            return guid;
        }};
    const model::Guid hull{write("Hull.asset", model::AssetKind::mesh)};
    const model::Guid door{write("Door.asset", model::AssetKind::mesh)};
    write("Door wood.asset", model::AssetKind::texture);
    REQUIRE(state.project.has_value());
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): required above
    state.project->scenes = {{.path = "Scenes/Main.scene", .scene = {.name = "Main"}}};
    model::finish_asset_scan(state);
    std::vector<model::Guid> actors;
    for (u32 i{0}; i < 2; ++i)
    {
        actors.push_back(model::add_actor(state, model::make_actor_of_part("actor::MeshPart")).value_or(model::Guid{}));
    }
    const auto mesh{[&](const size_t index)
                    { return model::mesh_of(model::find_actor(active_scene(editor), actors.at(index))->parts.at(0)); }};
    const auto choose{[&](const char *const filter, const char *const row)
                      {
                          return editor.run(
                              "choose",
                              [=](ImGuiTestContext *const context)
                              {
                                  context->Yield(3);
                                  context->ItemClick(details("##geometry").c_str());
                                  context->Yield(2);
                                  if (*filter != 0)
                                  {
                                      context->ItemInputValue("//$FOCUSED/##filter", filter);
                                  }
                                  CHECK_FALSE(context->ItemExists("//$FOCUSED/Door wood.asset/##row"));
                                  CHECK(context->ItemExists("//$FOCUSED/Hull.asset/##row") == (*filter == 0));
                                  context->ItemClick(row);
                                  context->Yield(2);
                              });
                      }};
    state.selection = model::select_actor(actors[0]);
    CHECK(choose("DOO", "//$FOCUSED/Door.asset/##row"));
    CHECK(mesh(0) == door);
    CHECK_FALSE(mesh(1).is_valid());
    CHECK(ImGui::GetCurrentContext()->OpenPopupStack.empty());

    // Another list starts without the old filter, and the choice goes to both.
    state.selection = model::select_actors(actors);
    CHECK(choose("", "//$FOCUSED/Hull.asset/##row"));
    CHECK(mesh(0) == hull);
    CHECK(mesh(1) == hull);
    REQUIRE(model::undo(state));
    CHECK(mesh(0) == door);
    CHECK_FALSE(mesh(1).is_valid());
    REQUIRE(model::redo(state));
    CHECK(choose("", "//$FOCUSED/none/##row"));
    CHECK_FALSE(mesh(0).is_valid());
    CHECK_FALSE(mesh(1).is_valid());
    REQUIRE(model::undo(state));
    CHECK(editor.run(
        "reset",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->ItemClick(details("Geometry/" ICON_LC_UNDO_2 "##reset").c_str());
            context->Yield(2);
        }));
    CHECK_FALSE(mesh(0).is_valid());
    CHECK_FALSE(mesh(1).is_valid());
    CHECK(state.problem.empty());

    // Of an instance only the prefab can change it.
    REQUIRE(model::undo(state));
    REQUIRE(model::save_as_prefab(state, actors[0]).has_value());
    state.selection = model::select_actor(actors[0]);
    CHECK(editor.run(
        "instance",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            CHECK((context->ItemInfo(details("##geometry").c_str()).ItemFlags & ImGuiItemFlags_Disabled) != 0);
            CHECK_FALSE(context->ItemExists(details("Geometry/" ICON_LC_UNDO_2 "##reset").c_str()));
        }));
}

TEST_CASE("assets panel: imports show how far they are")
{
    ImportingEditor importing;
    Editor &editor{importing.editor};
    editor.state.import.progress = {
        {.id = 1, .name = "a.fbx", .fraction = 0.25f},
        {.id = 2, .name = "b.png"},
        {.id = 3, .name = "c.png", .state = model::ProgressState::done},
        {.id = 4, .name = "d.png", .state = model::ProgressState::failed, .problem = "It is bad."}};
    CHECK(editor.run(
        "draw",
        [](ImGuiTestContext *const context)
        {
            context->Yield(3);
            context->WindowFocus("//###Assets");
            context->Yield(2);
        }));
    CHECK(window("Assets")->DockTabIsVisible);
    CHECK(editor.state.import.progress.size() == 4);
}

TEST_SUITE_END();
