// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "NewProject.h"

#include "Core/Log.h"
#include "FileNames.h"
#include "JsonFile.h"
#include "NewActor.h"
#include "PathText.h"
#include "Platform/FileActions.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace primal::editor::model
{
namespace
{

auto write_project(const ProjectTemplate &project_template, const Project &project) -> bool
{
    const std::filesystem::path folder{project.file.parent_path()};
    const std::filesystem::path data{folder / project_data_folder};
    std::error_code error{};
    std::filesystem::create_directories(data, error);
    platform::set_hidden(data);
    for (const std::string &name : project_template.folders)
    {
        if (!error)
        {
            std::filesystem::create_directories(folder / path_from_utf8(name), error);
        }
    }
    if (error)
    {
        log::error(log::Category::editor, "The folders of {} can't be made.", to_utf8(folder));
        return false;
    }
    // A project works without its picture.
    std::filesystem::copy_file(project_template.screenshot, data / screenshot_name, error);
    if (error)
    {
        log::warning(log::Category::editor, "{} can't be copied.", to_utf8(project_template.screenshot));
    }
    return save_project(project).has_value();
}

}

auto read_templates(const std::filesystem::path &templates_folder) -> std::vector<ProjectTemplate>
{
    std::vector<std::filesystem::path> folders;
    std::error_code error{};
    for (std::filesystem::directory_iterator it{templates_folder, error}, end{}; !error && it != end;
         it.increment(error))
    {
        folders.push_back(it->path());
    }
    std::ranges::sort(folders);

    std::vector<ProjectTemplate> templates;
    for (const std::filesystem::path &folder : folders)
    {
        const std::filesystem::path file{folder / "template.json"};
        const auto json{read_json(file)};
        if (!json)
        {
            continue; // read_json() logs a broken file; a folder without one is no template
        }
        const auto name{json->is_object() ? json->find("name") : json->end()};
        if (name == json->end() || !name->is_string())
        {
            log::warning(log::Category::editor, "The project template {} has no name.", to_utf8(file));
            continue;
        }
        ProjectTemplate project_template{
            .name = name->get<std::string>(),
            .icon = folder / "Icon.png",
            .screenshot = folder / screenshot_name,
            .folders = {}};
        if (const auto list{json->find("folders")}; list != json->end() && list->is_array())
        {
            for (const json_value &entry : *list)
            {
                if (entry.is_string())
                {
                    project_template.folders.push_back(entry.get<std::string>());
                }
            }
        }
        templates.push_back(std::move(project_template));
    }
    return templates;
}

auto to_message(const NewProjectError error) -> std::string_view
{
    switch (error)
    {
        case NewProjectError::empty_name: return "Type a name for the project.";
        case NewProjectError::forbidden_character: return "The name can't contain < > : \" / \\ | ? *";
        case NewProjectError::reserved_name: return "Windows reserves this name for a device.";
        case NewProjectError::trailing_dot: return "The name can't end with a dot.";
        case NewProjectError::bad_location: return "Choose the folder to make the project in.";
        case NewProjectError::folder_not_empty: return "A folder with this name is there already, and isn't empty.";
        case NewProjectError::cannot_write: return "The project can't be written there.";
    }
    return {};
}

auto check_new_project(const std::string_view name, const std::filesystem::path &location)
    -> std::expected<void, NewProjectError>
{
    const std::string_view trimmed{trim(name)};
    if (trimmed.empty())
    {
        return std::unexpected{NewProjectError::empty_name};
    }
    if (std::ranges::any_of(trimmed, is_forbidden_in_file_name))
    {
        return std::unexpected{NewProjectError::forbidden_character};
    }
    if (trimmed.ends_with('.'))
    {
        return std::unexpected{NewProjectError::trailing_dot};
    }
    if (is_reserved_file_name(trimmed))
    {
        return std::unexpected{NewProjectError::reserved_name};
    }
    if (!location.is_absolute())
    {
        return std::unexpected{NewProjectError::bad_location};
    }
    const std::filesystem::path folder{location / path_from_utf8(trimmed)};
    std::error_code error{};
    if (std::filesystem::exists(folder, error) &&
        (!std::filesystem::is_directory(folder, error) || !std::filesystem::is_empty(folder, error)))
    {
        return std::unexpected{NewProjectError::folder_not_empty};
    }
    return {};
}

auto create_project(
    const ProjectTemplate &project_template,
    const std::string_view name,
    const std::filesystem::path &location) -> std::expected<Project, NewProjectError>
{
    if (const auto checked{check_new_project(name, location)}; !checked)
    {
        return std::unexpected{checked.error()};
    }
    const std::string project_name{trim(name)};
    const std::filesystem::path folder{location / path_from_utf8(project_name)};
    Project project{
        .name = project_name,
        .file = folder / path_from_utf8(project_name + ".primal"),
        .scenes = {{.path = "Scenes/Main.scene", .scene = make_scene("Main")}}};

    std::error_code error{};
    std::filesystem::create_directories(location, error);
    const bool is_folder_new{std::filesystem::create_directory(folder, error)};
    if (!write_project(project_template, project))
    {
        if (is_folder_new)
        {
            std::filesystem::remove_all(folder, error);
        }
        return std::unexpected{NewProjectError::cannot_write};
    }
    log::info(log::Category::editor, "Made the project {}.", to_utf8(project.file));
    return project;
}

}
