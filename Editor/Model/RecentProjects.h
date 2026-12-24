// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "JsonError.h"
#include "Project.h"

#include <expected>
#include <filesystem>
#include <string>
#include <vector>

// The projects opened last, newest first, in a file of the editor's settings folder.
namespace primal::editor::model
{

struct RecentProject
{
    std::string name;
    std::filesystem::path file; // the .primal file; it may be gone
    std::string date;           // when it was opened last, "2026-12-23" in local time

    auto operator==(const RecentProject &) const -> bool = default;
};

// An empty list for a missing file, and for a broken one, which is kept as "<name>.bad". An error when the file is
// there and can't be read: writing it now would lose the list.
[[nodiscard]] auto read_recent_projects(const std::filesystem::path &file)
    -> std::expected<std::vector<RecentProject>, JsonError>;

// Puts the project first with today's date. The others stay, also those whose file is gone: it may be on a drive that
// isn't there now.
[[nodiscard]] auto add_recent_project(const std::filesystem::path &file, const Project &project)
    -> std::expected<void, JsonError>;

}
