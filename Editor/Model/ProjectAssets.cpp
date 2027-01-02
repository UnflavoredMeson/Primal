// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ProjectAssets.h"

#include "BackgroundJob.h"
#include "EditorState.h"

#include <utility>

namespace primal::editor::model
{

struct ProjectAssets::Scan
{
    std::filesystem::path folder;
    AssetLibrary before;
    AssetLibrary result;
    BackgroundJob job; // the last member: it uses the others
};

auto content_folder(const Project &project) -> std::filesystem::path
{
    return project.file.parent_path() / "Content";
}

auto update_assets(EditorState &state) -> void
{
    ProjectAssets &assets{state.assets};
    if (assets.scan && assets.scan->job.is_done())
    {
        if (assets.scan->folder == assets.folder)
        {
            assets.library = std::move(assets.scan->result);
        }
        assets.scan.reset();
    }
    const std::filesystem::path folder{state.project ? content_folder(*state.project) : std::filesystem::path{}};
    if (folder != assets.folder)
    {
        assets.folder = folder;
        assets.library = {};
        assets.selected.clear();
        assets.is_scan_wanted = true;
    }
    if (assets.scan || !assets.is_scan_wanted)
    {
        return;
    }
    assets.is_scan_wanted = false;
    if (folder.empty())
    {
        return;
    }
    assets.scan = std::make_shared<ProjectAssets::Scan>();
    assets.scan->folder = folder;
    assets.scan->before = assets.library;
    assets.scan->job =
        BackgroundJob{[scan = assets.scan.get()] { scan->result = AssetLibrary::scan(scan->folder, scan->before); }};
}

auto finish_asset_scan(EditorState &state) -> void
{
    do
    {
        if (state.assets.scan)
        {
            state.assets.scan->job.wait();
        }
        update_assets(state);
    } while (state.assets.scan);
}

}
