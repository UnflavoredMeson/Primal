// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ProjectActions.h"

#include "Core/Log.h"
#include "PathText.h"
#include "Platform/FileActions.h"
#include "PrefabEditing.h"

#include <optional>
#include <system_error>
#include <utility>

namespace primal::editor::model
{
namespace
{

auto open_project(EditorState &state, const std::filesystem::path &file) -> void
{
    auto project{load_project(file)};
    if (!project)
    {
        show_browser(state, BrowserTab::open);
        state.problem = to_message(project.error());
        return;
    }
    const f32 fly_speed{state.camera.fly_speed}; // a setting of the user, not of the project
    state.camera = {};
    state.camera.set_fly_speed(fly_speed);
    state.project = std::move(*project);
    state.prefab_session.reset();
    state.history = {};
    state.saved_version = state.history.version();
    state.selection = {};
    state.browser.is_shown = false;
    state.browser.are_lists_current = false;
    state.problem.clear();
    log::info(log::Category::editor, "Opened the project {}.", to_utf8(state.project->file));
    if (!add_recent_project(state.recent_projects_file, *state.project))
    {
        log::warning(log::Category::editor, "The list of recent projects wasn't saved.");
    }
}

auto create_and_open(EditorState &state) -> void
{
    const BrowserState &browser{state.browser};
    if (browser.selected_template >= browser.templates.size())
    {
        return;
    }
    const auto project{create_project(
        browser.templates[browser.selected_template], browser.new_name, path_from_utf8(browser.new_location))};
    state.browser.checked_name.reset(); // its folder is there now
    if (!project)
    {
        state.problem = to_message(project.error());
        return;
    }
    open_project(state, project->file);
}

// What the action would lose.
auto save_for(EditorState &state, const ProjectAction &action) -> bool
{
    if (state.prefab_session)
    {
        if (is_prefab_modified(state) && !save_opened_prefab(state))
        {
            return false;
        }
        if (action.type == ProjectAction::Type::close_prefab)
        {
            return true;
        }
        close_prefab(state);
    }
    return save_open_project(state);
}

auto run(EditorState &state, const ProjectAction &action) -> void
{
    switch (action.type)
    {
        case ProjectAction::Type::open: open_project(state, action.file); break;
        case ProjectAction::Type::create: create_and_open(state); break;
        case ProjectAction::Type::close_prefab: close_prefab(state); break;
        case ProjectAction::Type::exit: state.is_exit_wanted = true; break;
    }
}

}

auto request(EditorState &state, const ProjectAction &action) -> void
{
    // The project's own changes can wait when only the prefab is closed.
    if (action.type == ProjectAction::Type::close_prefab ? !is_prefab_modified(state) : !is_modified(state))
    {
        run(state, action);
    }
    else if (!state.prompt || action.type == ProjectAction::Type::exit)
    {
        state.prompt = action;
        state.problem.clear();
    }
}

auto is_modified(const EditorState &state) -> bool
{
    const auto &session{state.prefab_session};
    return state.project.has_value() && (state.history.version() != state.saved_version ||
                                         (session.has_value() && session->history.version() != session->saved_version));
}

auto save_open_project(EditorState &state) -> bool
{
    if (!state.project)
    {
        return false;
    }
    if (state.prefab_session)
    {
        return save_opened_prefab(state);
    }
    if (const auto saved{save_project(*state.project)}; !saved)
    {
        state.problem = to_message(saved.error());
        return false;
    }
    state.saved_version = state.history.version();
    state.problem.clear();
    return true;
}

auto resolve_prompt(EditorState &state, const PromptChoice choice) -> void
{
    if (!state.prompt)
    {
        return;
    }
    if (choice == PromptChoice::save && !save_for(state, *state.prompt))
    {
        return;
    }
    const ProjectAction action{*state.prompt};
    state.prompt.reset();
    state.problem.clear();
    if (choice != PromptChoice::cancel)
    {
        run(state, action);
    }
}

auto handle_dialog_results(EditorState &state) -> void
{
    if (const auto location{std::exchange(state.chosen_location, std::nullopt)})
    {
        state.browser.new_location = to_utf8(*location);
    }
    if (const auto file{std::exchange(state.chosen_project, std::nullopt)})
    {
        request(state, {.type = ProjectAction::Type::open, .file = *file});
    }
}

auto window_caption(const EditorState &state) -> std::string
{
    if (!state.project)
    {
        return "Primal Editor";
    }
    if (const Prefab *const prefab{opened_prefab(state)})
    {
        return prefab->name + (is_prefab_modified(state) ? "* - " : " - ") + state.project->name + " - Primal Editor";
    }
    return state.project->name + (is_modified(state) ? "* - Primal Editor" : " - Primal Editor");
}

auto show_browser(EditorState &state, const BrowserTab tab) -> void
{
    state.browser.is_shown = true;
    state.browser.tab = tab;
    state.browser.are_lists_current = false;
    state.browser.checked_name.reset();
    state.problem.clear();
}

auto update_browser_lists(EditorState &state) -> void
{
    BrowserState &browser{state.browser};
    if (browser.are_lists_current)
    {
        return;
    }
    browser.are_lists_current = true;
    browser.recent.clear();
    for (RecentProject &project : read_recent_projects(state.recent_projects_file).value_or({}))
    {
        std::error_code error{};
        const bool is_there{std::filesystem::is_regular_file(project.file, error)};
        browser.recent.push_back({.project = std::move(project), .is_there = is_there});
    }
    browser.templates = read_templates(state.templates_folder);
    browser.selected_recent = 0;
    if (browser.selected_template >= browser.templates.size())
    {
        browser.selected_template = 0;
    }
    if (browser.new_location.empty())
    {
        browser.new_location = to_utf8(platform::documents_folder() / "PrimalProjects");
    }
}

auto existing_folder(std::filesystem::path folder) -> std::filesystem::path
{
    std::error_code error{};
    while (folder.has_relative_path() && !std::filesystem::is_directory(folder, error))
    {
        folder = folder.parent_path();
    }
    return folder;
}

auto check_new_project(BrowserState &browser) -> void
{
    if (browser.checked_name == browser.new_name && browser.checked_location == browser.new_location)
    {
        return;
    }
    browser.checked_name = browser.new_name;
    browser.checked_location = browser.new_location;
    const auto checked{check_new_project(browser.new_name, path_from_utf8(browser.new_location))};
    browser.new_problem = checked ? std::nullopt : std::optional{checked.error()};
}

}
