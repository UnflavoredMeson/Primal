// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ProjectBrowser.h"

#include "Layout.h"
#include "Model/PathText.h"
#include "Model/PrefabEditing.h"
#include "Model/ProjectActions.h"
#include "Platform/Dialogs.h"
#include "Platform/FileActions.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <array>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace primal::editor::panels
{
namespace
{

// In letters of the font's size.
constexpr math::v2 window_size{.x = 62.f, .y = 36.f};
constexpr f32 list_width{34.f};
constexpr f32 footer_height{2.6f}; // the row of buttons below a list

using model::ProjectAction;

auto open_recent(model::EditorState &state) -> void
{
    const model::BrowserState &browser{state.browser};
    // A copy: opening reads the list again.
    const std::filesystem::path file{browser.recent[browser.selected_recent].project.file};
    model::request(state, {.type = ProjectAction::Type::open, .file = file});
}

// Another project's file. What the user chose is handled in the next frame (handle_dialog_results()).
auto browse_for_project(model::EditorState &state) -> void
{
    constexpr std::array filters{platform::FileFilter{.name = "Primal project", .pattern = "primal"}};
    platform::show_open_file_dialog(
        state.window,
        filters,
        platform::documents_folder(),
        [&state](const std::optional<std::filesystem::path> &file) { state.chosen_project = file; });
}

auto draw_open_tab(model::EditorState &state) -> void
{
    model::BrowserState &browser{state.browser};
    bool is_open_wanted{false};
    ui::begin_region("##recent", {.x = list_width, .y = -footer_height});
    if (browser.recent.empty())
    {
        ui::text(ui::Color::disabled, "No recent projects");
    }
    for (u32 i{0}; i < browser.recent.size(); ++i)
    {
        const auto &[project, is_there]{browser.recent[i]};
        const ui::RowResult row{ui::list_row({
            .id = std::format("recent {}", i),
            .title = project.name,
            .detail = model::to_utf8(project.file.parent_path()),
            .note = is_there ? project.date : "missing",
            .is_selected = i == browser.selected_recent,
            .is_dimmed = !is_there,
        })};
        if (row.is_clicked)
        {
            browser.selected_recent = i;
        }
        is_open_wanted = is_open_wanted || (row.is_double_clicked && is_there);
    }
    ui::end_region();
    const bool has_selection{browser.selected_recent < browser.recent.size()};
    const bool is_there{has_selection && browser.recent[browser.selected_recent].is_there};
    ui::same_line();
    ui::begin_region("##picture", {.x = 0.f, .y = -footer_height});
    if (is_there)
    {
        const std::filesystem::path &file{browser.recent[browser.selected_recent].project.file};
        ui::picture(file.parent_path() / model::project_data_folder / model::screenshot_name);
    }
    ui::end_region();

    is_open_wanted = ui::primary_button(ICON_LC_FOLDER_OPEN " Open", is_there) || is_open_wanted;
    ui::same_line();
    if (ui::button("Browse..."))
    {
        browse_for_project(state);
    }
    if (is_open_wanted)
    {
        open_recent(state);
    }
}

auto draw_new_tab(model::EditorState &state) -> void
{
    model::BrowserState &browser{state.browser};
    ui::begin_region("##templates", {.x = list_width, .y = 0.f});
    if (browser.templates.empty())
    {
        ui::text(ui::Color::error, "The editor's ProjectTemplates folder is missing.");
    }
    for (u32 i{0}; i < browser.templates.size(); ++i)
    {
        const ui::RowResult row{ui::list_row({
            .id = std::format("template {}", i),
            .title = browser.templates[i].name,
            .detail = {},
            .note = {},
            .picture = browser.templates[i].icon,
            .is_selected = i == browser.selected_template,
        })};
        if (row.is_clicked)
        {
            browser.selected_template = i;
        }
    }
    ui::end_region();
    ui::same_line();
    ui::begin_region("##new project", {});
    if (browser.selected_template < browser.templates.size())
    {
        ui::picture(browser.templates[browser.selected_template].screenshot);
    }
    ui::text(ui::Color::disabled, "Name");
    static_cast<void>(ui::live_text_field("##name", browser.new_name, "", 0.f));
    ui::text(ui::Color::disabled, "Location");
    static_cast<void>(ui::live_text_field("##location", browser.new_location, "", -3.f));
    ui::same_line();
    if (ui::icon_button(ICON_LC_FOLDER "##choose", "Choose a folder"))
    {
        platform::show_choose_folder_dialog(
            state.window,
            model::existing_folder(model::path_from_utf8(browser.new_location)),
            [&state](const std::optional<std::filesystem::path> &folder) { state.chosen_location = folder; });
    }
    model::check_new_project(browser);
    const bool can_create{!browser.new_problem && browser.selected_template < browser.templates.size()};
    if (ui::primary_button(ICON_LC_FILE_PLUS " Create", can_create))
    {
        model::request(state, {.type = ProjectAction::Type::create});
    }
    if (browser.new_problem)
    {
        ui::wrapped_text(ui::Color::warning, model::to_message(*browser.new_problem));
    }
    ui::end_region();
}

auto draw_unsaved_prompt(model::EditorState &state) -> void
{
    if (!state.prompt || !state.project || !ui::begin_modal("Unsaved changes"))
    {
        return;
    }
    const model::Prefab *const prefab{model::opened_prefab(state)};
    const bool is_for_prefab{prefab != nullptr && state.prompt->type == model::ProjectAction::Type::close_prefab};
    ui::text(
        ui::Color::text, std::format("Save the changes to {}?", is_for_prefab ? prefab->name : state.project->name));
    if (!state.problem.empty())
    {
        ui::text(ui::Color::error, state.problem);
    }
    std::optional<model::PromptChoice> choice{};
    if (ui::primary_button("Save"))
    {
        choice = model::PromptChoice::save;
    }
    ui::same_line();
    if (ui::button("Don't Save"))
    {
        choice = model::PromptChoice::discard;
    }
    ui::same_line();
    if (ui::button("Cancel"))
    {
        choice = model::PromptChoice::cancel;
    }
    if (choice)
    {
        model::resolve_prompt(state, *choice);
    }
    ui::end_modal(!state.prompt);
}

}

auto draw_project_browser(model::EditorState &state) -> void
{
    model::BrowserState &browser{state.browser};
    if (!browser.is_shown)
    {
        draw_unsaved_prompt(state);
        return;
    }
    model::update_browser_lists(state);
    bool is_open{true};
    if (!ui::begin_modal("Projects", window_size, state.project ? &is_open : nullptr))
    {
        browser.is_shown = is_open;
        return;
    }
    constexpr std::array tabs{
        std::pair{model::BrowserTab::open, ICON_LC_FOLDER_OPEN " Open Project"},
        std::pair{model::BrowserTab::new_project, ICON_LC_FILE_PLUS " New Project"}};
    for (const auto &[tab, label] : tabs)
    {
        if (ui::choice_button(label, browser.tab == tab))
        {
            browser.tab = tab;
            state.problem.clear();
        }
        ui::same_line();
    }
    ui::text(ui::Color::error, state.prompt ? std::string{} : state.problem);
    ui::separator();
    if (browser.tab == model::BrowserTab::open)
    {
        draw_open_tab(state);
    }
    else
    {
        draw_new_tab(state);
    }
    draw_unsaved_prompt(state); // inside: ImGui stacks a modal on the one that opened it
    browser.is_shown = browser.is_shown && is_open;
    ui::end_modal(!browser.is_shown);
}

}
