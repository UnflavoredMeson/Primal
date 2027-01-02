// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "AssetsPanel.h"

#include "ImportWindow.h"
#include "Layout.h"
#include "Model/FileError.h"
#include "Model/Import.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <string>
#include <string_view>

namespace primal::editor::panels
{
namespace
{

auto note_of(const model::LibraryAsset &asset) -> std::string
{
    if (asset.problem)
    {
        return std::string{model::to_message(*asset.problem)};
    }
    return asset.hidden_by.empty() ? std::string{} : "A copy of " + asset.hidden_by;
}

auto draw_toolbar(model::EditorState &state) -> void
{
    if (ui::button(ICON_LC_IMPORT " Import...", state.project.has_value()))
    {
        choose_files_to_import(state);
    }
    ui::same_line();
    if (ui::button(ICON_LC_ROTATE_CW " Re-import...", !state.assets.selected.empty()))
    {
        static_cast<void>(model::open_reimport(state, state.assets.selected));
    }
    ui::same_line();
    if (ui::icon_button(ICON_LC_REFRESH_CW "##refresh", "Look for changed files", state.project.has_value()))
    {
        state.assets.is_scan_wanted = true;
    }
}

auto draw_asset(model::EditorState &state, const model::LibraryAsset &asset) -> void
{
    const bool is_texture{asset.info.kind == model::AssetKind::texture};
    const std::string_view name{
        std::string_view{asset.path}.substr(0, asset.path.size() - model::asset_extension.size())};
    const ui::RowResult row{ui::list_row({
        .id = asset.path,
        .title = std::string{is_texture ? ICON_LC_IMAGE " " : ICON_LC_BOX " "}.append(name),
        .detail = {},
        .note = note_of(asset),
        .is_selected = state.assets.selected == asset.path,
        .is_dimmed = asset.problem.has_value(),
    })};
    if (row.is_clicked)
    {
        state.assets.selected = asset.path;
    }
    if (ui::begin_context_menu("asset"))
    {
        state.assets.selected = asset.path;
        if (ui::menu_item("Re-import..."))
        {
            static_cast<void>(model::open_reimport(state, asset.path));
        }
        ui::end_context_menu();
    }
}

}

auto draw_assets_panel(model::EditorState &state) -> void
{
    draw_toolbar(state);
    ui::separator();
    draw_import_progress(state);
    if (ui::begin_region("##assets"))
    {
        const auto assets{state.assets.library.assets()};
        if (assets.empty())
        {
            ui::text(
                ui::Color::disabled,
                state.project ? "The project has no assets. Import FBX files and images." : "No project is open.");
        }
        ui::clipped_rows(static_cast<u32>(assets.size()), [&](const u32 index) { draw_asset(state, assets[index]); });
    }
    ui::end_region();
}

}
