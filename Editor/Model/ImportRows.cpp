// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorState.h"
#include "Import.h"
#include "PathText.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <system_error>
#include <utility>

namespace primal::editor::model
{
namespace
{

// Images that can be read make up a group.
auto is_ready_texture(const ImportWindow &window, const size_t row) -> bool
{
    return row < window.rows.size() && window.rows[row].kind == AssetKind::texture &&
           window.rows[row].state == RowState::ready;
}

auto is_source_of(const ImportWindow &window, const size_t row, const size_t source) -> bool
{
    return row < window.rows.size() && source < window.rows[row].sources.size();
}

auto resolved(const std::filesystem::path &path) -> std::filesystem::path
{
    std::error_code error{};
    std::filesystem::path result{std::filesystem::weakly_canonical(path, error)};
    if (error)
    {
        result = path.lexically_normal();
    }
    return result.has_filename() ? result : result.parent_path();
}

}

auto remove_selected_rows(ImportWindow &window) -> void
{
    std::erase_if(window.rows, [](const ImportRow &row) { return row.is_selected; });
    if (window.rows.empty())
    {
        close_import_window(window);
    }
}

auto set_import_folder(EditorState &state, const std::filesystem::path &folder) -> bool
{
    ImportWindow &window{state.import.window};
    if (!state.project)
    {
        return false;
    }
    const std::filesystem::path relative{resolved(folder).lexically_relative(resolved(content_folder(*state.project)))};
    if (relative.empty() || *relative.begin() == "..")
    {
        window.problem = "Assets have to be in the project's Content folder.";
        return false;
    }
    window.problem.clear();
    const std::string text{relative == "." ? std::string{} : to_portable_text(relative)};
    for (ImportRow &row : window.rows)
    {
        if (row.is_selected && !row.reimport)
        {
            row.folder = text;
        }
    }
    return true;
}

auto can_group(const ImportWindow &window, const size_t row, const size_t target) -> bool
{
    return row != target && is_ready_texture(window, row) && is_ready_texture(window, target) &&
           window.rows[row].sources.size() == 1 && !window.rows[row].reimport;
}

auto group_rows(ImportWindow &window, const size_t row, const size_t target) -> void
{
    if (can_group(window, row, target))
    {
        window.rows[target].sources.push_back(window.rows[row].sources.front());
        window.rows.erase(window.rows.begin() + static_cast<std::ptrdiff_t>(row));
    }
}

auto can_move_source(const ImportRow &row, const size_t source, const bool is_up) -> bool
{
    const size_t first{row.reimport ? 0u : 1u};
    return source >= first && (is_up ? source > first : source + 1 < row.sources.size());
}

auto move_source(ImportWindow &window, const size_t row, const size_t source, const bool is_up) -> void
{
    if (is_source_of(window, row, source) && can_move_source(window.rows[row], source, is_up))
    {
        auto &sources{window.rows[row].sources};
        std::swap(sources[source], sources[is_up ? source - 1 : source + 1]);
    }
}

auto ungroup_source(ImportState &import, const size_t row, const size_t source) -> void
{
    ImportWindow &window{import.window};
    if (source == 0 || !is_source_of(window, row, source))
    {
        return;
    }
    ImportRow &group{window.rows[row]};
    ImportRow single{group};
    single.id = import.next_id++;
    single.sources = {group.sources[source]};
    single.reimport.reset();
    check_sources(single);
    remove_source(window, row, source);
    window.rows.insert(window.rows.begin() + static_cast<std::ptrdiff_t>(row) + 1, std::move(single));
}

auto remove_source(ImportWindow &window, const size_t row, const size_t source) -> void
{
    if (is_source_of(window, row, source) && window.rows[row].sources.size() > 1)
    {
        ImportRow &group{window.rows[row]};
        group.sources.erase(group.sources.begin() + static_cast<std::ptrdiff_t>(source));
        check_sources(group);
    }
}

auto replace_source(ImportWindow &window, const u64 row_id, const size_t source, const std::filesystem::path &file)
    -> void
{
    const auto row{std::ranges::find(window.rows, row_id, &ImportRow::id)};
    if (row != window.rows.end() && source < row->sources.size())
    {
        row->sources[source] = file;
        check_sources(*row);
    }
}

auto check_sources(ImportRow &row) -> void
{
    row.problem.clear();
    row.groups.clear();
    row.scanned_coalesced.reset();
    row.state = row.kind == AssetKind::mesh ? RowState::scanning : RowState::ready;
    for (const std::filesystem::path &source : row.sources)
    {
        std::error_code error{};
        if (!std::filesystem::is_regular_file(source, error))
        {
            row.problem = std::format("{} isn't there.", to_utf8(source));
        }
        else if (kind_made_from(source) != row.kind)
        {
            row.problem = std::format("{} is of a kind that can't be imported.", to_utf8(source.filename()));
        }
        else
        {
            continue;
        }
        row.state = RowState::refused;
        return;
    }
}

}
