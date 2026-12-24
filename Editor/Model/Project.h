// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "FileError.h"
#include "Scene.h"

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// A game project: its <name>.primal file, which lists the scenes, and a file for each scene.
namespace primal::editor::model
{

struct ProjectScene
{
    std::string path; // relative to the project's folder, with '/' on every system
    Scene scene{};
    // Why it couldn't be opened. It stays in the list, and saving leaves its file alone.
    std::optional<FileError> problem;

    [[nodiscard]] auto operator==(const ProjectScene &) const -> bool = default;
};

struct Project
{
    std::string name;
    std::filesystem::path file; // the .primal file; the project's folder is the one that holds it
    std::vector<ProjectScene> scenes;
    u32 active_scene{0}; // an index into scenes; means nothing without any
};

// A scene that can't be opened doesn't fail the project, see ProjectScene::problem.
[[nodiscard]] auto load_project(const std::filesystem::path &file) -> std::expected<Project, FileError>;
// Writes the scenes, then the project. Nothing is written when one of the scenes can't be saved as it is.
[[nodiscard]] auto save_project(const Project &project) -> std::expected<void, FileError>;

}
