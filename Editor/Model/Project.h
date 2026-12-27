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
#include <string_view>
#include <vector>

// A game project: its <name>.primal file, which lists the scenes, a file for each scene, and the prefabs in its Prefabs
// folder.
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
    // By name, which is the name of the file. They are written when they change, not with the project.
    std::vector<Prefab> prefabs;
};

[[nodiscard]] auto prefab_file(const Project &project, std::string_view name) -> std::filesystem::path;
// Copies the prefabs into their instances again, in every scene. False when an instance or something
// on it lost data, see update_instances().
auto update_all_instances(Project &project) -> bool;

// A scene that can't be opened doesn't fail the project, see ProjectScene::problem. Nor does a prefab: it is
// left out, and its instances wait for it.
[[nodiscard]] auto load_project(const std::filesystem::path &file) -> std::expected<Project, FileError>;
// Writes the scenes, then the project. Nothing is written when one of the scenes can't be saved as it is.
[[nodiscard]] auto save_project(const Project &project) -> std::expected<void, FileError>;

}
