// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ImportWindow.h"

#include "Layout.h"
#include "Model/Import.h"
#include "Model/PathText.h"
#include "Platform/Dialogs.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace primal::editor::panels
{
namespace
{

using model::ImportRow;
using model::MeshImportSettings;
using model::RowState;
using model::TextureImportSettings;

constexpr math::v2 window_size{.x = 52.f, .y = 40.f}; // in letters
constexpr f32 rows_height{16.f};
constexpr const char *row_payload{"import row"};
constexpr const char *image_pattern{"bmp;png;jpg;jpeg;tif;tiff;tga;dds;hdr"};

// A change of the rows, made once all of them are drawn.
using row_action = std::function<void(model::EditorState &)>;

// Keeps what a dialog chose for the next frame.
auto choice_of(const model::Project &project, const model::ImportChoice::Type type) -> model::ImportChoice
{
    return {.type = type, .project = project.file};
}

auto choose_folder(model::EditorState &state) -> void
{
    if (!state.project)
    {
        return;
    }
    platform::show_choose_folder_dialog(
        state.window,
        model::content_folder(*state.project),
        [&state, choice = choice_of(*state.project, model::ImportChoice::Type::folder)](
            const std::optional<std::filesystem::path> &folder) mutable
        {
            if (folder)
            {
                choice.paths = {*folder};
                state.import.choice = choice;
            }
        });
}

auto choose_source(model::EditorState &state, const ImportRow &row, const size_t source) -> void
{
    if (!state.project)
    {
        return;
    }
    const std::array filters{
        row.kind == model::AssetKind::mesh ? platform::FileFilter{.name = "FBX", .pattern = "fbx"}
                                           : platform::FileFilter{.name = "Images", .pattern = image_pattern}};
    auto choice{choice_of(*state.project, model::ImportChoice::Type::source)};
    choice.row = row.id;
    choice.source = source;
    platform::show_open_file_dialog(
        state.window,
        filters,
        state.project->file.parent_path(),
        [&state, choice](const std::optional<std::filesystem::path> &file) mutable
        {
            if (file)
            {
                choice.paths = {*file};
                state.import.choice = choice;
            }
        });
}

auto joined(const std::vector<model::ImportTarget> &targets) -> std::string
{
    std::string text;
    for (const model::ImportTarget &target : targets)
    {
        text += (text.empty() ? "" : ", ") + target.path.substr(0, target.path.size() - model::asset_extension.size());
    }
    return text;
}

auto detail_of(const model::EditorState &state, const ImportRow &row) -> std::string
{
    switch (row.state)
    {
        case RowState::scanning: return "Reading...";
        case RowState::refused: return row.problem;
        case RowState::ready: return joined(model::targets_of(state.assets.library, row));
    }
    return {};
}

auto index_from(const std::optional<std::string> &payload) -> std::optional<size_t>
{
    size_t index{0};
    if (!payload || std::from_chars(payload->data(), payload->data() + payload->size(), index).ec != std::errc{})
    {
        return std::nullopt;
    }
    return index;
}

auto select_row(std::vector<ImportRow> &rows, const size_t clicked, const bool is_added) -> void
{
    for (size_t i{0}; i < rows.size(); ++i)
    {
        rows[i].is_selected = i == clicked ? !is_added || !rows[i].is_selected : is_added && rows[i].is_selected;
    }
}

// The images that make up a texture, or the files that an asset is made from again.
auto draw_sources(const ImportRow &row, const size_t index, row_action &action) -> void
{
    for (size_t source{0}; source < row.sources.size(); ++source)
    {
        const auto label{[&](const char *const icon, const char *const name)
                         { return std::format("{}##{} {} {}", icon, name, row.id, source); }};
        const auto move_button{
            [&](const char *const icon, const char *const name, const bool is_up)
            {
                if (ui::icon_button(label(icon, name).c_str(), name, model::can_move_source(row, source, is_up)))
                {
                    action = [index, source, is_up](model::EditorState &state)
                    { model::move_source(state.import.window, index, source, is_up); };
                }
                ui::same_line();
            }};
        move_button(ICON_LC_ARROW_UP, "Move up", true);
        move_button(ICON_LC_ARROW_DOWN, "Move down", false);
        if (ui::icon_button(label(ICON_LC_UNGROUP, "Ungroup").c_str(), "Ungroup", source > 0))
        {
            action = [index, source](model::EditorState &state) { model::ungroup_source(state.import, index, source); };
        }
        ui::same_line();
        if (ui::icon_button(label(ICON_LC_X, "Remove").c_str(), "Remove", row.sources.size() > 1))
        {
            action = [index, source](model::EditorState &state)
            { model::remove_source(state.import.window, index, source); };
        }
        ui::same_line();
        if (ui::icon_button(label(ICON_LC_FOLDER_SEARCH, "Replace").c_str(), "Choose another file"))
        {
            action = [index, source](model::EditorState &state)
            { choose_source(state, state.import.window.rows[index], source); };
        }
        ui::same_line();
        ui::text(ui::Color::disabled, std::format("{}. {}", source + 1, model::to_utf8(row.sources[source])));
    }
}

auto draw_rows(model::EditorState &state) -> void
{
    std::vector<ImportRow> &rows{state.import.window.rows};
    row_action action;
    ui::begin_region("##rows", {.x = 0.f, .y = rows_height});
    for (size_t i{0}; i < rows.size(); ++i)
    {
        const ImportRow &row{rows[i]};
        const std::string file{model::to_utf8(row.sources.front().filename())};
        const char *const icon{row.kind == model::AssetKind::mesh ? ICON_LC_BOX : ICON_LC_IMAGE};
        const ui::RowResult result{ui::list_row({
            .id = std::format("row {}", row.id),
            .title = std::format("{} {}", icon, row.reimport ? row.reimport->path : file),
            .detail = detail_of(state, row),
            .note = row.reimport         ? "Again"
                    : row.folder.empty() ? "Content"
                                         : "Content/" + row.folder,
            .is_selected = row.is_selected,
            .has_problem = row.state == RowState::refused,
        })};
        ui::drag_source(row_payload, std::to_string(i), file);
        if (const auto dragged{index_from(ui::drop_target(row_payload))};
            dragged && model::can_group(state.import.window, *dragged, i))
        {
            action = [dragged = *dragged, i](model::EditorState &s) { model::group_rows(s.import.window, dragged, i); };
        }
        if (result.is_clicked)
        {
            select_row(rows, i, result.is_ctrl_down);
        }
        if (row.sources.size() > 1 || row.reimport)
        {
            draw_sources(row, i, action);
        }
    }
    ui::end_region();
    if (action)
    {
        action(state);
    }
}

// One setting of the selected rows: `edit` changes a value.
template <class Settings, class T, class Edit>
auto draw_setting(
    model::ImportWindow &window,
    const char *const label,
    const char *const tooltip,
    T Settings::*const member,
    const Edit &edit) -> void
{
    auto [value, is_mixed]{model::shared_setting(window, member)};
    ui::property_label(label, tooltip);
    ui::begin_mixed(is_mixed);
    if (edit(std::format("##{}", label).c_str(), value).changed)
    {
        model::set_setting(window, member, value);
    }
    ui::end_mixed();
}

auto edit_flag(const char *const id, bool &value) -> ui::EditResult
{
    return ui::checkbox(id, value);
}

// For an enum whose values are the indices of the names.
template <class T>
auto edit_choice(const std::span<const std::string> names)
{
    return [names](const char *const id, T &value)
    {
        u32 index{std::to_underlying(value)};
        const ui::EditResult result{ui::combo(id, names, index)};
        value = static_cast<T>(index);
        return result;
    };
}

auto edit_count(const s64 min, const s64 max)
{
    return [min, max](const char *const id, u32 &value)
    {
        s64 number{value};
        const ui::EditResult result{ui::drag_integer(id, number, min, max)};
        value = static_cast<u32>(std::clamp(number, min, max));
        return result;
    };
}

auto edit_number(const f32 speed, const f32 min, const f32 max)
{
    return [speed, min, max](const char *const id, f32 &value) { return ui::drag_number(id, value, speed, min, max); };
}

auto draw_mesh_settings(model::ImportWindow &window) -> void
{
    if (!ui::begin_section("Meshes"))
    {
        return;
    }
    if (ui::begin_property_grid("##mesh settings"))
    {
        draw_setting(
            window,
            "Compute normals",
            "Instead of using those in the file",
            &MeshImportSettings::calculate_normals,
            edit_flag);
        draw_setting(
            window,
            "Smoothing angle",
            "Sharper edges than this, in degrees, stay hard when normals are computed",
            &MeshImportSettings::smoothing_angle,
            edit_number(1.f, 0.f, 180.f));
        draw_setting(
            window,
            "Compute tangents",
            "Instead of using those in the file",
            &MeshImportSettings::calculate_tangents,
            edit_flag);
        draw_setting(
            window,
            "Reverse handedness",
            "For a file whose z axis points the other way",
            &MeshImportSettings::reverse_handedness,
            edit_flag);
        draw_setting(
            window,
            "Coalesce meshes",
            "One mesh of all in a group with the same material",
            &MeshImportSettings::coalesce_meshes,
            edit_flag);
        ui::end_property_grid();
    }
    ui::end_section();
}

auto draw_cube_settings(model::ImportWindow &window) -> void
{
    draw_setting(
        window,
        "Prefilter",
        "Makes the diffuse and the specular map of an environment light, two assets",
        &TextureImportSettings::prefilter_cubemap,
        edit_flag);
    draw_setting(
        window,
        "Mirror",
        "For a picture that is seen from the inside",
        &TextureImportSettings::mirror_cubemap,
        edit_flag);
    const auto prefilter{model::shared_setting(window, &TextureImportSettings::prefilter_cubemap)};
    if (!prefilter.value || prefilter.is_mixed)
    {
        draw_setting(
            window,
            "Face size",
            "Of a cube that is made from one picture",
            &TextureImportSettings::cubemap_size,
            edit_count(16, 4096));
    }
}

auto draw_texture_settings(model::ImportWindow &window) -> void
{
    // In the order of the enums' values.
    static const std::array<std::string, 3> shapes{"2D", "3D", "Cube"};
    static const std::array<std::string, 10> formats{
        "Best fit",
        "BC1 (color, 1 bit alpha)",
        "BC3 (color and alpha)",
        "BC4 (one channel)",
        "BC5 (two channels)",
        "BC6H (HDR)",
        "BC7 (color and alpha, best)",
        "RGBA8",
        "RGBA16F",
        "RGBA32F"};
    static const std::array<std::string, 3> color_spaces{"From the file", "sRGB", "Linear"};
    if (!ui::begin_section("Textures"))
    {
        return;
    }
    if (ui::begin_property_grid("##texture settings"))
    {
        draw_setting(
            window,
            "Shape",
            "Several images make an array, a volume or the faces of a cube",
            &TextureImportSettings::shape,
            edit_choice<tools::TextureShape>(shapes));
        const auto shape{model::shared_setting(window, &TextureImportSettings::shape)};
        if (shape.value == tools::TextureShape::cube || shape.is_mixed)
        {
            draw_cube_settings(window);
        }
        draw_setting(
            window, "Format", nullptr, &TextureImportSettings::format, edit_choice<tools::TextureFormat>(formats));
        const auto format{model::shared_setting(window, &TextureImportSettings::format)};
        if (format.value == tools::TextureFormat::bc1 || format.is_mixed)
        {
            draw_setting(
                window,
                "Alpha threshold",
                "Pixels with less alpha are clear in BC1",
                &TextureImportSettings::alpha_threshold,
                edit_number(0.01f, 0.f, 1.f));
        }
        draw_setting(
            window,
            "Color space",
            nullptr,
            &TextureImportSettings::color_space,
            edit_choice<tools::ColorSpace>(color_spaces));
        draw_setting(window, "Normal map", nullptr, &TextureImportSettings::is_normal_map, edit_flag);
        draw_setting(
            window,
            "Mip levels",
            "0 makes all of them, down to one pixel",
            &TextureImportSettings::mip_levels,
            edit_count(0, 14));
        ui::end_property_grid();
    }
    ui::end_section();
}

auto draw_replace_question(model::EditorState &state) -> void
{
    model::ImportWindow &window{state.import.window};
    if (!window.asks_to_replace || !ui::begin_modal("Replace assets?"))
    {
        return;
    }
    constexpr size_t shown{10};
    const std::vector<std::string> replaced{model::find_replaced(state)};
    ui::text(ui::Color::text, "These assets exist already. What uses them gets the new ones.");
    for (size_t i{0}; i < std::min(replaced.size(), shown); ++i)
    {
        ui::text(ui::Color::disabled, replaced[i]);
    }
    if (replaced.size() > shown)
    {
        ui::text(ui::Color::disabled, std::format("and {} more", replaced.size() - shown));
    }
    if (ui::primary_button("Replace"))
    {
        window.asks_to_replace = false;
        static_cast<void>(model::start_import(state, true));
    }
    ui::same_line();
    if (ui::button("Cancel"))
    {
        window.asks_to_replace = false;
    }
    ui::end_modal(!window.asks_to_replace);
}

auto draw_buttons(model::EditorState &state) -> void
{
    model::ImportWindow &window{state.import.window};
    const auto clashes{model::find_clashes(state)};
    const std::string warning{
        clashes.empty() ? window.problem
                        : std::format("{} would be written twice. Change a folder or remove a file.", clashes.front())};
    ui::text(ui::Color::warning, warning);
    const bool is_any_selected{std::ranges::any_of(window.rows, &ImportRow::is_selected)};
    if (ui::primary_button("Import", model::can_start_import(state)))
    {
        static_cast<void>(model::start_import(state, false));
        return;
    }
    ui::same_line();
    if (ui::button("Folder...", is_any_selected))
    {
        choose_folder(state);
    }
    ui::same_line();
    if (ui::button("Remove", is_any_selected))
    {
        model::remove_selected_rows(window);
        return;
    }
    ui::same_line();
    if (ui::button("Cancel"))
    {
        model::close_import_window(window);
    }
}

}

auto choose_files_to_import(model::EditorState &state) -> void
{
    if (!state.project)
    {
        return;
    }
    static const std::string all{std::string{"fbx;"} + image_pattern};
    const std::array filters{
        platform::FileFilter{.name = "FBX files and images", .pattern = all.c_str()},
        platform::FileFilter{.name = "FBX", .pattern = "fbx"},
        platform::FileFilter{.name = "Images", .pattern = image_pattern}};
    platform::show_open_files_dialog(
        state.window,
        filters,
        state.project->file.parent_path(),
        [&state, choice = choice_of(*state.project, model::ImportChoice::Type::files)](
            const std::vector<std::filesystem::path> &files) mutable
        {
            choice.paths = files;
            state.import.choice = choice;
        });
}

auto draw_import_window(model::EditorState &state) -> void
{
    model::ImportWindow &window{state.import.window};
    // It waits behind the question about unsaved changes and the project browser.
    if (!window.is_open || state.prompt || state.browser.is_shown || !ui::begin_modal("Import", window_size))
    {
        return;
    }
    ui::text(ui::Color::disabled, "The settings are for the selected files. Drop an image on another to group them.");
    draw_rows(state);
    ui::separator();
    ui::begin_region("##settings", {.x = 0.f, .y = -5.f});
    const auto has_selected{[&](const model::AssetKind kind)
                            {
                                return std::ranges::any_of(
                                    window.rows,
                                    [kind](const ImportRow &row) { return row.is_selected && row.kind == kind; });
                            }};
    if (has_selected(model::AssetKind::mesh))
    {
        draw_mesh_settings(window);
    }
    if (has_selected(model::AssetKind::texture))
    {
        draw_texture_settings(window);
    }
    ui::end_region();
    draw_buttons(state);
    draw_replace_question(state);
    ui::end_modal(!window.is_open);
}

auto draw_import_progress(const model::EditorState &state) -> void
{
    for (const model::ImportProgress &progress : state.import.progress)
    {
        switch (progress.state)
        {
            case model::ProgressState::running: ui::progress_bar(progress.fraction, progress.name); break;
            case model::ProgressState::done: ui::text(ui::Color::disabled, progress.name + " is imported."); break;
            case model::ProgressState::failed:
                ui::text(ui::Color::error, std::format("{}: {}", progress.name, progress.problem));
                break;
        }
    }
}

auto draw_import_summary(const model::EditorState &state) -> void
{
    const auto &all{state.import.progress};
    const auto failed{std::ranges::find(all, model::ProgressState::failed, &model::ImportProgress::state)};
    if (failed != all.end())
    {
        ui::text(ui::Color::warning, std::format(ICON_LC_TRIANGLE_ALERT " {}: {}", failed->name, failed->problem));
    }
    const auto running{std::ranges::count(all, model::ProgressState::running, &model::ImportProgress::state)};
    if (running == 0)
    {
        return;
    }
    // Those that ended count too, so that the bar doesn't go back.
    const f32 fraction{std::ranges::fold_left(
        all,
        0.f,
        [](const f32 sum, const model::ImportProgress &progress)
        { return sum + (progress.state == model::ProgressState::running ? progress.fraction.value_or(0.f) : 1.f); })};
    ui::progress_bar(fraction / static_cast<f32>(all.size()), std::format("Importing {}", running), 14.f);
}

}
