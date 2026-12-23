// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorUi.h"

#include "Layout.h"
#include "LogPanel.h"
#include "Model/ProjectActions.h"
#include "ProjectBrowser.h"
#include "Registry.h"
#include "Viewport.h"

#include <IconsLucide.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace primal::editor::panels
{
namespace
{

constexpr const char *viewport_title{"Viewport"};
constexpr const char *log_title{"Log"};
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
            if (ui::menu_item(std::string{item_name(item)}.c_str()))
            {
                item.run(state);
            }
        }
        ui::end_menu();
    }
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

}

auto register_editor_panels() -> void
{
    register_panel({.title = viewport_title, .icon = ICON_LC_CAMERA, .draw = &draw_viewport_panel, .is_flush = true});
    register_panel({.title = log_title, .icon = ICON_LC_SCROLL_TEXT, .draw = &draw_log_panel});
    register_menu_item(
        {.path = "File/New Project...",
         .run = [](model::EditorState &state) { model::show_browser(state, model::BrowserTab::new_project); }});
    register_menu_item(
        {.path = "File/Open Project...",
         .run = [](model::EditorState &state) { model::show_browser(state, model::BrowserTab::open); }});
    register_menu_item(
        {.path = "File/Exit",
         .run = [](model::EditorState &state) { model::request(state, {.type = model::ProjectAction::Type::exit}); }});
    register_menu_item(
        {.path = "View/Reset Layout", .run = [](model::EditorState &state) { state.is_layout_reset_wanted = true; }});
}

auto draw_editor_ui(model::EditorState &state) -> void
{
    state.log.update();
    model::handle_dialog_results(state);
    state.viewport.is_visible = false; // the panel says otherwise when it is drawn
    draw_menu_bar(state);
    const u32 dock{ui::dock_space()};
    if (state.is_layout_reset_wanted)
    {
        state.is_layout_reset_wanted = false;
        ui::dock_default_layout(dock, viewport_title, log_title);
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
    draw_project_browser(state);
}

}
