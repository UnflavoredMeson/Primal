// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Project.h"

#include "Core/Log.h"
#include "FileFormat.h"
#include "PathText.h"
#include "PrefabInstances.h"
#include "SceneFile.h"

#include <algorithm>
#include <string_view>
#include <system_error>
#include <utility>

namespace primal::editor::model
{
namespace
{

constexpr const char *prefab_folder{"Prefabs"};
constexpr const char *prefab_extension{".prefab"};
constexpr FileFormat project_format{.name = "primal-project", .version = 1};

// Whether the path stays in the project's folder and means the same on every system.
auto is_inside_project(const std::string_view path) -> bool
{
    if (path.empty() || path.find_first_of("\\:") != std::string_view::npos)
    {
        return false;
    }
    const std::filesystem::path normal{path_from_utf8(path).lexically_normal()};
    return !normal.has_root_path() && normal.has_filename() && *normal.begin() != ".." && normal != ".";
}

auto prefab_files(const std::filesystem::path &folder) -> std::vector<std::filesystem::path>
{
    std::vector<std::filesystem::path> files;
    std::error_code error{};
    for (std::filesystem::directory_iterator entry{folder, error}, end{}; !error && entry != end;
         entry.increment(error))
    {
        std::error_code file_error{};
        if (entry->path().extension() == prefab_extension && entry->is_regular_file(file_error))
        {
            files.push_back(entry->path());
        }
    }
    std::ranges::sort(files);
    return files;
}

auto load_prefabs(const std::filesystem::path &folder) -> std::vector<Prefab>
{
    std::vector<Prefab> prefabs;
    for (const std::filesystem::path &file : prefab_files(folder))
    {
        auto prefab{load_prefab(file)};
        if (!prefab)
        {
            log::error(
                log::Category::editor, "The prefab {} isn't opened: {}", to_utf8(file), to_message(prefab.error()));
            continue;
        }
        if (const Prefab *const other{find_prefab(prefabs, prefab->guid)})
        {
            log::error(
                log::Category::editor,
                "The prefab {} isn't opened: its file is a copy of {}, and scenes couldn't tell them apart.",
                to_utf8(file),
                other->name);
            continue;
        }
        prefab->name = to_utf8(file.stem()); // someone may have renamed the file
        prefabs.push_back(*std::move(prefab));
    }
    std::ranges::sort(prefabs, {}, &Prefab::name);
    return prefabs;
}

auto load_project_scene(const Project &project, std::string path) -> ProjectScene
{
    ProjectScene entry{.path = std::move(path)};
    if (!is_inside_project(entry.path))
    {
        log::error(log::Category::editor, "The scene {} is outside the project's folder.", entry.path);
        entry.problem = FileError::outside_project;
        return entry;
    }
    auto scene{load_scene(project.file.parent_path() / path_from_utf8(entry.path), project.prefabs)};
    if (!scene)
    {
        log::error(log::Category::editor, "The scene {} isn't opened: {}", entry.path, to_message(scene.error()));
        entry.problem = scene.error();
        return entry;
    }
    entry.scene = std::move(*scene);
    return entry;
}

}

auto prefab_file(const Project &project, const std::string_view name) -> std::filesystem::path
{
    return project.file.parent_path() / prefab_folder / path_from_utf8(std::string{name} + prefab_extension);
}

auto update_all_instances(Project &project) -> bool
{
    bool are_all_kept{true};
    for (ProjectScene &scene : project.scenes)
    {
        if (!scene.problem)
        {
            are_all_kept = update_instances(scene.scene, project.prefabs, scene.path) && are_all_kept;
        }
    }
    return are_all_kept;
}

auto load_project(const std::filesystem::path &file) -> std::expected<Project, FileError>
{
    const auto json{read_format(file, project_format)};
    if (!json)
    {
        return std::unexpected{json.error()};
    }
    const auto fail{[&](const std::string_view reason)
                    {
                        log::warning(log::Category::editor, "{} can't be opened: {}.", to_utf8(file), reason);
                        return std::unexpected{FileError::bad_data};
                    }};
    const auto name{json->find("name")};
    if (name == json->end() || !name->is_string() || name->get_ref<const std::string &>().empty())
    {
        return fail("it has no name");
    }
    Project project{.name = name->get<std::string>(), .file = file};
    project.prefabs = load_prefabs(file.parent_path() / prefab_folder);
    const auto scenes{json->find("scenes")};
    if (scenes == json->end())
    {
        return project; // the first projects had none
    }
    if (!scenes->is_array() || !std::ranges::all_of(*scenes, [](const json_value &path) { return path.is_string(); }))
    {
        return fail("its scenes aren't a list of paths");
    }
    for (const json_value &path : *scenes)
    {
        project.scenes.push_back(load_project_scene(project, path.get<std::string>()));
    }
    if (const auto active{json->find("active_scene")}; active != json->end())
    {
        const auto scene{std::ranges::find_if(
            project.scenes, [&](const ProjectScene &candidate) { return *active == candidate.path; })};
        if (scene != project.scenes.end())
        {
            project.active_scene = static_cast<u32>(scene - project.scenes.begin());
        }
        else
        {
            log::warning(log::Category::editor, "{}: the active scene isn't in the list.", to_utf8(file));
        }
    }
    return project;
}

auto save_project(const Project &project) -> std::expected<void, FileError>
{
    const std::filesystem::path folder{project.file.parent_path()};
    for (const ProjectScene &entry : project.scenes)
    {
        if (entry.problem)
        {
            continue;
        }
        if (!is_inside_project(entry.path))
        {
            log::error(log::Category::editor, "The scene {} is outside the project's folder.", entry.path);
            return std::unexpected{FileError::outside_project};
        }
        if (!can_save(folder / path_from_utf8(entry.path), entry.scene))
        {
            return std::unexpected{FileError::bad_data};
        }
    }
    json_value json = begin_format(project_format);
    json["name"] = project.name;
    json["scenes"] = json_value::array();
    for (const ProjectScene &entry : project.scenes)
    {
        if (!entry.problem)
        {
            if (const auto saved{save_scene(folder / path_from_utf8(entry.path), entry.scene)}; !saved)
            {
                return saved;
            }
        }
        json["scenes"].push_back(entry.path);
    }
    if (project.active_scene < project.scenes.size())
    {
        json["active_scene"] = project.scenes[project.active_scene].path;
    }
    if (!write_json(project.file, json))
    {
        return std::unexpected{FileError::cannot_write};
    }
    return {};
}

}
