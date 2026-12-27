// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "AssetLibrary.h"
#include "Project.h"

#include <filesystem>
#include <memory>
#include <string>

namespace primal::editor::model
{

struct EditorState;

// What the editor knows about the open project's assets. The Content folder is read in a background job, so that the
// library can be a little behind the disk.
struct ProjectAssets
{
    struct Scan;

    std::filesystem::path folder; // the one that `library` is of
    AssetLibrary library;
    std::shared_ptr<Scan> scan; // the running one
    std::string selected;       // the path of the one that is selected in the Assets panel
    bool is_scan_wanted{false}; // something changed on disk, or may have
};

[[nodiscard]] auto content_folder(const Project &project) -> std::filesystem::path;

// Once in each frame: takes the result of a scan, and starts another when one is wanted or the project changed.
auto update_assets(EditorState &state) -> void;
// Until the library is up to date, for tests and the end of the editor.
auto finish_asset_scan(EditorState &state) -> void;

}
