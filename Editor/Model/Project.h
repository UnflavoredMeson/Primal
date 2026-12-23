// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

// A game project: its <name>.primal file, JSON text with the format's name and version.
namespace primal::editor::model
{

struct Project
{
    std::string name;
    std::filesystem::path file; // the .primal file; the project's folder is the one that holds it
};

enum class ProjectError : u8
{
    missing_file,
    cannot_read,
    not_a_project, // not JSON, or without what a project file has
    newer_version, // written by a later editor, whose data this one would lose
    cannot_write,
};
// The message for the user; the log has the details.
[[nodiscard]] auto to_message(ProjectError error) -> std::string_view;

[[nodiscard]] auto load_project(const std::filesystem::path &file) -> std::expected<Project, ProjectError>;
[[nodiscard]] auto save_project(const Project &project) -> std::expected<void, ProjectError>;

}
