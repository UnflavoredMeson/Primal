// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "RecentProjects.h"

#include "Common/PlatformDetection.h"
#include "JsonFile.h"
#include "PathText.h"

#include <ctime>
#include <format>
#include <utility>

namespace primal::editor::model
{
namespace
{

auto today() -> std::string
{
    const std::time_t now{std::time(nullptr)};
    std::tm local{};
#if PRIMAL_PLATFORM_WINDOWS
    ::localtime_s(&local, &now);
#else
    ::localtime_r(&now, &local);
#endif
    return std::format("{:04}-{:02}-{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
}

// Empty when it isn't there or isn't text.
auto text_of(const nlohmann::json &object, const char *const key) -> std::string
{
    const auto value{object.find(key)};
    return value != object.end() && value->is_string() ? value->get<std::string>() : std::string{};
}

}

auto read_recent_projects(const std::filesystem::path &file) -> std::expected<std::vector<RecentProject>, JsonError>
{
    const auto json{read_json(file)};
    if (!json && json.error() == JsonError::missing_file)
    {
        return {};
    }
    if (!json && json.error() != JsonError::bad_format)
    {
        return std::unexpected{json.error()};
    }
    const bool has_list{json && json->is_object() && json->contains("projects") && (*json)["projects"].is_array()};
    if (!has_list)
    {
        keep_bad_file(file);
        return {};
    }
    std::vector<RecentProject> projects;
    for (const nlohmann::json &entry : (*json)["projects"])
    {
        if (!entry.is_object())
        {
            continue;
        }
        RecentProject project{
            .name = text_of(entry, "name"),
            .file = path_from_utf8(text_of(entry, "file")),
            .date = text_of(entry, "date")};
        if (!project.name.empty() && !project.file.empty())
        {
            projects.push_back(std::move(project));
        }
    }
    return projects;
}

auto add_recent_project(const std::filesystem::path &file, const Project &project) -> std::expected<void, JsonError>
{
    const auto known{read_recent_projects(file)};
    if (!known)
    {
        return std::unexpected{known.error()};
    }
    std::vector<RecentProject> projects{
        {.name = project.name, .file = project.file.lexically_normal(), .date = today()}};
    for (const RecentProject &other : *known)
    {
        if (other.file.lexically_normal() != projects.front().file)
        {
            projects.push_back(other);
        }
    }
    nlohmann::json list = nlohmann::json::array();
    for (const RecentProject &entry : projects)
    {
        list.push_back({{"name", entry.name}, {"file", to_utf8(entry.file)}, {"date", entry.date}});
    }
    return write_json(file, {{"projects", std::move(list)}});
}

}
