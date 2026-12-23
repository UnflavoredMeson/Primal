// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Project.h"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// New game projects from the templates in ProjectTemplates/ next to the editor.
namespace primal::editor::model
{

struct ProjectTemplate
{
    std::string name; // "Empty Project", ...
    std::filesystem::path icon;
    std::filesystem::path screenshot;
    std::vector<std::string> folders; // made in the new project
};

// The folder of a project with what the editor keeps for itself, and the picture of the project in it.
constexpr const char *project_data_folder{".Primal"};
constexpr const char *screenshot_name{"Screenshot.png"};

// Every folder with a readable template.json, sorted by the folders' names.
[[nodiscard]] auto read_templates(const std::filesystem::path &templates_folder) -> std::vector<ProjectTemplate>;

enum class NewProjectError : u8
{
    empty_name,
    forbidden_character, // not allowed in a file name on Windows or Linux
    reserved_name,       // CON, NUL.txt, ...: a device on Windows
    trailing_dot,        // Windows drops it
    bad_location,        // not an absolute path
    folder_not_empty,    // <location>/<name> is there already, and isn't an empty folder
    cannot_write,
};
[[nodiscard]] auto to_message(NewProjectError error) -> std::string_view;

// Checks a name (spaces around it don't count) and a location, on every system by the rules of all: a project moves
// between them.
[[nodiscard]] auto check_new_project(std::string_view name, const std::filesystem::path &location)
    -> std::expected<void, NewProjectError>;

// Makes <location>/<name>/ with the template's folders and <name>.primal, and returns the project. When it fails, a
// folder it made is removed again.
[[nodiscard]] auto create_project(
    const ProjectTemplate &project_template,
    std::string_view name,
    const std::filesystem::path &location) -> std::expected<Project, NewProjectError>;

}
