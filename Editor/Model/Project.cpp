// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Project.h"

#include "Core/Log.h"
#include "JsonFile.h"
#include "PathText.h"

#include <utility>

namespace primal::editor::model
{
namespace
{

constexpr const char *format_name{"primal-project"};
constexpr s64 format_version{1};

}

auto to_message(const ProjectError error) -> std::string_view
{
    switch (error)
    {
        case ProjectError::missing_file: return "The project file doesn't exist.";
        case ProjectError::cannot_read: return "The project file can't be read.";
        case ProjectError::not_a_project: return "The file isn't a project of this editor.";
        case ProjectError::newer_version: return "The project was saved by a newer version of the editor.";
        case ProjectError::cannot_write: return "The project file can't be written.";
    }
    return {};
}

auto load_project(const std::filesystem::path &file) -> std::expected<Project, ProjectError>
{
    const auto json{read_json(file)};
    if (!json)
    {
        switch (json.error())
        {
            case JsonError::missing_file: return std::unexpected{ProjectError::missing_file};
            case JsonError::bad_format: return std::unexpected{ProjectError::not_a_project};
            default: return std::unexpected{ProjectError::cannot_read};
        }
    }
    const auto fail{[&](const ProjectError error, const std::string_view reason)
                    {
                        log::warning(log::Category::editor, "{} can't be opened: {}.", to_utf8(file), reason);
                        return std::unexpected{error};
                    }};
    if (!json->is_object() || json->value("format", nlohmann::json{}) != format_name)
    {
        return fail(ProjectError::not_a_project, "it isn't a project file");
    }
    const auto file_version{json->find("version")};
    if (file_version == json->end() || !file_version->is_number_integer() || *file_version < 1)
    {
        return fail(ProjectError::not_a_project, "it has no format version");
    }
    if (*file_version > format_version)
    {
        return fail(ProjectError::newer_version, "its format is newer than this editor");
    }
    const auto name{json->find("name")};
    if (name == json->end() || !name->is_string() || name->get_ref<const std::string &>().empty())
    {
        return fail(ProjectError::not_a_project, "it has no name");
    }
    return Project{.name = name->get<std::string>(), .file = file};
}

auto save_project(const Project &project) -> std::expected<void, ProjectError>
{
    if (!write_json(project.file, {{"format", format_name}, {"version", format_version}, {"name", project.name}}))
    {
        return std::unexpected{ProjectError::cannot_write};
    }
    return {};
}

}
