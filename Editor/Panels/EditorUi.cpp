// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorUi.h"

#include "AssetsPanel.h"
#include "Details.h"
#include "ImportWindow.h"
#include "Layout.h"
#include "LogPanel.h"
#include "Model/Edits.h"
#include "Model/GizmoDrag.h"
#include "Model/Import.h"
#include "Model/ProjectActions.h"
#include "Model/ProjectAssets.h"
#include "Outliner.h"
#include "ProjectBrowser.h"
#include "Registry.h"
#include "Theme.h"
#include "Viewport.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace primal::editor::panels
{
namespace
{

constexpr const char *viewport_title{"Viewport"};
constexpr const char *log_title{"Log"};
constexpr const char *assets_title{"Assets"};
constexpr const char *outliner_title{"Outliner"};
constexpr const char *details_title{"Details"};
constexpr std::string_view view_menu{"View"}; // also lists the panels

auto draw_panel_list() -> void
{
    const auto panels{registered_panels()};
    for (u32 i{0}; i < panels.size(); ++i)
    {
        bool is_open{is_panel_open(i)};
        if (ui::menu_item(panels[i].title, is_open))
        {
            set_panel_open(i, is_open);
        }
    }
}

auto draw_menu_bar(model::EditorState &state) -> void
{
    if (!ui::begin_menu_bar())
    {
        return;
    }
    std::vector<std::string_view> names{menus()};
    if (!std::ranges::contains(names, view_menu))
    {
        names.push_back(view_menu);
    }
    for (const std::string_view menu : names)
    {
        if (!ui::begin_menu(std::string{menu}.c_str()))
        {
            continue;
        }
        if (menu == view_menu)
        {
            draw_panel_list();
        }
        for (const MenuItem &item : menu_items_of(menu))
        {
            const std::string label{item.label != nullptr ? item.label(state) : std::string{item_name(item)}};
            // The label may change, the id doesn't.
            const std::string name{std::format("{}###{}", label, item_name(item))};
            if (ui::menu_item(name.c_str(), item.shortcut, item.is_enabled == nullptr || item.is_enabled(state)))
            {
                item.run(state);
            }
        }
        ui::end_menu();
    }
    // The browser and the prompt show it themselves.
    if (!state.problem.empty() && !state.browser.is_shown && !state.prompt)
    {
        ui::text(ui::Color::warning, ICON_LC_TRIANGLE_ALERT " " + state.problem);
    }
    draw_import_summary(state);
    ui::end_menu_bar();
}

auto draw_panel(const u32 index, const PanelInfo &panel, model::EditorState &state) -> void
{
    std::string label{panel.icon};
    if (!label.empty())
    {
        label += "  ";
    }
    label += panel.title;
    bool is_open{true};
    if (ui::begin_panel(label, panel.title, is_open, panel.is_flush))
    {
        panel.draw(state);
    }
    ui::end_panel();
    if (!is_open)
    {
        set_panel_open(index, false);
    }
}

auto has_project(const model::EditorState &state) -> bool
{
    return state.project.has_value();
}

auto has_open_scenes(const model::EditorState &state) -> bool
{
    return state.project && !state.prefab_session;
}

auto has_opened_prefab(const model::EditorState &state) -> bool
{
    return state.prefab_session.has_value();
}

auto has_selection(const model::EditorState &state) -> bool
{
    return state.selection.kind != model::SelectionKind::none;
}

auto register_gizmo_items() -> void
{
    register_menu_item(
        {.path = "Edit/Move",
         .run = [](model::EditorState &state) { state.gizmo.operation = model::GizmoOperation::move; },
         .shortcut = "W"});
    register_menu_item(
        {.path = "Edit/Rotate",
         .run = [](model::EditorState &state) { state.gizmo.operation = model::GizmoOperation::rotate; },
         .shortcut = "E"});
    register_menu_item(
        {.path = "Edit/Scale",
         .run = [](model::EditorState &state) { state.gizmo.operation = model::GizmoOperation::scale; },
         .shortcut = "R"});
}

auto register_edit_menu() -> void
{
    register_menu_item(
        {.path = "Edit/Undo",
         .run = [](model::EditorState &state) { static_cast<void>(model::undo(state)); },
         .shortcut = "Ctrl+Z",
         .is_enabled = [](const model::EditorState &state) { return state.history.can_undo(); },
         .label = [](const model::EditorState &state) { return std::format("Undo {}", state.history.undo_label()); }});
    register_menu_item(
        {.path = "Edit/Redo",
         .run = [](model::EditorState &state) { static_cast<void>(model::redo(state)); },
         .shortcut = "Ctrl+Y",
         .is_enabled = [](const model::EditorState &state) { return state.history.can_redo(); },
         .label = [](const model::EditorState &state) { return std::format("Redo {}", state.history.redo_label()); }});
    register_menu_item(
        {.path = "Edit/Cut", .run = &cut_selected, .shortcut = "Ctrl+X", .is_enabled = &can_copy_selected});
    register_menu_item(
        {.path = "Edit/Copy", .run = &copy_selected, .shortcut = "Ctrl+C", .is_enabled = &can_copy_selected});
    register_menu_item({.path = "Edit/Paste", .run = &paste, .shortcut = "Ctrl+V", .is_enabled = &can_paste});
    register_menu_item(
        {.path = "Edit/Duplicate", .run = &duplicate_selected, .shortcut = "Ctrl+D", .is_enabled = &can_copy_selected});
    register_menu_item(
        {.path = "Edit/Rename", .run = &start_rename, .shortcut = "F2", .is_enabled = &can_rename_selected});
    register_menu_item(
        {.path = "Edit/Delete",
         .run = [](model::EditorState &state) { model::report(state, model::remove_selected(state)); },
         .shortcut = "Del",
         .is_enabled = &has_selection});
}

// A panel that the layout file has no place for, since it is newer than the file.
auto is_layout_outdated() -> bool
{
    const auto panels{registered_panels()};
    for (u32 i{0}; i < panels.size(); ++i)
    {
        if (is_panel_open(i) && !ui::has_place(panels[i].title))
        {
            return true;
        }
    }
    return false;
}

}

auto register_editor_panels() -> void
{
    register_panel({.title = viewport_title, .icon = ICON_LC_CAMERA, .draw = &draw_viewport_panel, .is_flush = true});
    register_panel({.title = log_title, .icon = ICON_LC_SCROLL_TEXT, .draw = &draw_log_panel});
    register_panel({.title = assets_title, .icon = ICON_LC_PACKAGE, .draw = &draw_assets_panel});
    register_panel({.title = outliner_title, .icon = ICON_LC_LIST_TREE, .draw = &draw_outliner});
    register_panel({.title = details_title, .icon = ICON_LC_SLIDERS_HORIZONTAL, .draw = &draw_details});
    register_menu_item(
        {.path = "File/New Project...",
         .run = [](model::EditorState &state) { model::show_browser(state, model::BrowserTab::new_project); }});
    register_menu_item(
        {.path = "File/Open Project...",
         .run = [](model::EditorState &state) { model::show_browser(state, model::BrowserTab::open); }});
    register_menu_item({.path = "File/New Scene", .run = &add_new_scene, .is_enabled = &has_open_scenes});
    register_menu_item(
        {.path = "File/Save",
         .run = [](model::EditorState &state) { static_cast<void>(model::save_open_project(state)); },
         .shortcut = "Ctrl+S",
         .works_while_typing = true,
         .is_enabled = &has_project,
         .label = [](const model::EditorState &state)
         { return std::string{state.prefab_session ? "Save Prefab" : "Save"}; }});
    register_menu_item({.path = "File/Import...", .run = &choose_files_to_import, .is_enabled = &has_project});
    register_menu_item(
        {.path = "File/Close Prefab",
         .run = [](model::EditorState &state)
         { model::request(state, {.type = model::ProjectAction::Type::close_prefab}); },
         .is_enabled = &has_opened_prefab});
    register_menu_item(
        {.path = "File/Exit",
         .run = [](model::EditorState &state) { model::request(state, {.type = model::ProjectAction::Type::exit}); }});
    register_edit_menu();
    register_gizmo_items();
    register_menu_item(
        {.path = "View/Maximize View",
         .run = [](model::EditorState &state)
         { model::toggle_maximized(state.viewport.layout, model::active_view(state.viewport)); },
         .shortcut = "Alt+W",
         .is_enabled = [](const model::EditorState &state) { return model::is_any_view_visible(state.viewport); },
         .label = [](const model::EditorState &state)
         { return std::string{state.viewport.layout.maximized ? "Show All Views" : "Maximize View"}; }});
    register_menu_item(
        {.path = "View/Frame Selected", .run = &model::frame_selected, .shortcut = "F", .is_enabled = &has_selection});
    register_menu_item(
        {.path = "View/Reset Layout", .run = [](model::EditorState &state) { state.is_layout_reset_wanted = true; }});
}

auto draw_editor_ui(model::EditorState &state) -> void
{
    state.log.update();
    model::handle_dialog_results(state);
    model::update_assets(state);
    model::update_import(state, ui::frame_time());
    // It runs after the panels: a text that is being typed is committed first.
    const std::optional<MenuItem> pressed{pressed_menu_item(state)};
    if (pressed && ui::is_typing())
    {
        ui::end_typing();
    }
    if (!state.is_layout_checked)
    {
        state.is_layout_checked = true;
        state.is_layout_reset_wanted = state.is_layout_reset_wanted || is_layout_outdated();
    }
    draw_menu_bar(state);
    for (model::ViewState &view : state.viewport.views)
    {
        view.is_visible = false; // the panel says otherwise when it draws it
    }
    const u32 dock{ui::dock_space()};
    if (state.is_layout_reset_wanted)
    {
        state.is_layout_reset_wanted = false;
        ui::dock_default_layout(
            dock,
            {.center = viewport_title,
             .bottom = log_title,
             .bottom_behind = assets_title,
             .right_top = outliner_title,
             .right_bottom = details_title});
        for (u32 i{0}; i < registered_panels().size(); ++i)
        {
            set_panel_open(i, registered_panels()[i].is_open_by_default);
        }
    }
    for (u32 i{0}; i < registered_panels().size(); ++i)
    {
        if (is_panel_open(i))
        {
            const PanelInfo panel{registered_panels()[i]}; // a copy: the panel may register another one
            draw_panel(i, panel, state);
        }
    }
    if (!model::is_any_view_visible(state.viewport))
    {
        model::end_gizmo_drag(state); // its panel was closed or hidden
    }
    for (const auto &action : std::exchange(state.after_panels, {}))
    {
        action(state);
    }
    if (pressed)
    {
        pressed->run(state);
    }
    draw_import_window(state);
    draw_project_browser(state);
}

}
