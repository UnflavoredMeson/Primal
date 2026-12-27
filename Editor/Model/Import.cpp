// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Import.h"

#include "AssetFile.h"
#include "Common/PlatformDetection.h"
#include "ContentTools.h"
#include "Core/Log.h"
#include "EditorState.h"
#include "FileNames.h"
#include "ImportJobs.h"
#include "PathText.h"
#include "Platform/FileActions.h"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <ranges>
#include <set>
#include <system_error>
#include <utility>

namespace primal::editor::model
{
namespace
{

auto make_target(const AssetLibrary &library, const std::string &path) -> ImportTarget
{
    const LibraryAsset *const there{library.find_path(path)};
    return {.path = there != nullptr ? there->path : path, .is_there = there != nullptr};
}

auto path_in(const std::string &folder, const std::string_view name) -> std::string
{
    return std::format("{}{}{}{}", folder, folder.empty() ? "" : "/", name, asset_extension);
}

auto stem_of(const std::filesystem::path &file) -> std::string
{
    return to_utf8(file.stem());
}

// A name that isn't in `taken`, which gets it.
auto unique_name(std::set<std::string> &taken, const std::string &wanted) -> std::string
{
    std::string name{wanted};
    for (u32 number{2}; !taken.insert(file_name_key(name)).second; ++number)
    {
        name = std::format("{}_{}", wanted, number);
    }
    return name;
}

auto mesh_targets(const AssetLibrary &library, const ImportRow &row) -> std::vector<ImportTarget>
{
    std::vector<ImportTarget> targets;
    if (row.reimport)
    {
        if (find_group(row.groups, row.reimport->group))
        {
            targets.push_back(make_target(library, row.reimport->path));
            targets.back().is_own = true;
            targets.back().group = row.reimport->group;
        }
        return targets;
    }
    const std::string stem{stem_of(row.sources.front())};
    const bool is_only_one{row.groups.size() == 1};
    std::set<std::string> taken;
    std::map<std::string, u32> counts;
    for (const std::string &group : row.groups)
    {
        const std::string wanted{is_only_one ? stem : std::format("{}_{}", stem, group)};
        const std::string name{unique_name(taken, file_name_from(wanted))};
        targets.push_back(make_target(library, path_in(row.folder, name)));
        if (!is_only_one)
        {
            targets.back().group = {.name = group, .number = counts[group]++};
        }
    }
    return targets;
}

auto texture_targets(const AssetLibrary &library, const ImportRow &row) -> std::vector<ImportTarget>
{
    const std::string path{
        row.reimport ? row.reimport->path : path_in(row.folder, file_name_from(stem_of(row.sources.front())))};
    std::vector<ImportTarget> targets{make_target(library, path)};
    targets.front().is_own = row.reimport.has_value();
    if (!is_environment_light(row.texture))
    {
        return targets;
    }
    const LibraryAsset *const asset{row.reimport ? library.find_path(path) : nullptr};
    if (const LibraryAsset *const half{asset != nullptr ? other_half(library, *asset) : nullptr})
    {
        targets.push_back({.path = half->path, .is_there = true, .is_own = true});
    }
    else
    {
        const std::string name{path.substr(0, path.size() - asset_extension.size()) + "_diffuse_ibl"};
        targets.push_back(make_target(library, path_in({}, name)));
    }
    targets.back().map = tools::IblMap::diffuse;
    return targets;
}

// Null when there is none.
auto find_reimport(ImportWindow &window, const std::string &path) -> ImportRow *
{
    const auto row{std::ranges::find_if(
        window.rows, [&](const ImportRow &r) { return r.reimport && is_same_file_name(r.reimport->path, path); })};
    return row != window.rows.end() ? &*row : nullptr;
}

auto is_behind_another(const EditorState &state) -> bool
{
    return state.browser.is_shown || state.prompt;
}

auto show_window(ImportWindow &window, const Project &project) -> void
{
    if (!window.is_open)
    {
        window = {.is_open = true, .project = project.file};
    }
}

auto collect_scan(ImportWindow &window, const ImportScan &scan) -> void
{
    const auto row{std::ranges::find(window.rows, scan.row, &ImportRow::id)};
    if (row == window.rows.end() || row->sources.front() != scan.source)
    {
        return;
    }
    row->scanned_coalesced = scan.settings.coalesce_meshes; // start_scans() sees when that has changed
    row->groups = scan.groups.value_or(std::vector<std::string>{});
    row->state = RowState::ready;
    row->problem.clear();
    if (!scan.groups)
    {
        row->problem = to_message(scan.groups.error());
    }
    else if (row->reimport && !find_group(row->groups, row->reimport->group))
    {
        row->problem = std::format("The file doesn't have \"{}\" any more.", row->reimport->group.name);
    }
    if (!row->problem.empty())
    {
        row->state = RowState::refused;
    }
}

auto start_scans(ImportState &import) -> void
{
    for (ImportRow &row : import.window.rows)
    {
        const bool is_outdated{row.scanned_coalesced && *row.scanned_coalesced != row.mesh.coalesce_meshes};
        if (row.kind != AssetKind::mesh || (row.state != RowState::scanning && !is_outdated))
        {
            continue;
        }
        row.state = RowState::scanning;
        const bool is_running{std::ranges::any_of(
            import.scans,
            [&](const auto &scan)
            {
                return scan->row == row.id && scan->source == row.sources.front() &&
                       scan->settings.coalesce_meshes == row.mesh.coalesce_meshes;
            })};
        if (!is_running)
        {
            const auto &scan{import.scans.emplace_back(std::make_shared<ImportScan>())};
            scan->row = row.id;
            scan->source = row.sources.front();
            scan->settings = row.mesh;
            scan->job = BackgroundJob{[running = scan.get()] { run(*running); }};
        }
    }
}

// The diffuse half of the light that the row makes a plain texture of.
auto half_to_trash(const AssetLibrary &library, const ImportRow &row) -> const LibraryAsset *
{
    if (row.kind != AssetKind::texture || !row.reimport || is_environment_light(row.texture))
    {
        return nullptr;
    }
    const LibraryAsset *const asset{library.find_path(row.reimport->path)};
    return asset != nullptr ? other_half(library, *asset) : nullptr;
}

auto move_half_to_trash(const std::filesystem::path &half, const Guid &light) -> void
{
    // It may be another asset by now.
    const auto head{read_asset_head(half)};
    const auto link{head ? ibl_link_of(head->info) : std::nullopt};
    if (link && link->other == light && !platform::move_to_trash(half))
    {
        log::warning(log::Category::editor, "{} can't be moved to the trash.", to_utf8(half));
    }
}

auto finish_job(EditorState &state, const ImportJob &job, ImportProgress &progress) -> void
{
    progress.state = job.problem.empty() ? ProgressState::done : ProgressState::failed;
    progress.problem = job.problem;
    if (!job.problem.empty())
    {
        log::error(log::Category::editor, "{} wasn't imported: {}", progress.name, job.problem);
        return;
    }
    log::info(log::Category::editor, "Imported {}.", progress.name);
    if (job.half_to_trash)
    {
        if (const auto light{read_asset_head(job.content / path_from_utf8(job.targets.front().path))})
        {
            move_half_to_trash(*job.half_to_trash, light->info.guid);
        }
    }
    if (state.project && state.project->file == job.project)
    {
        state.assets.is_scan_wanted = true;
    }
}

auto collect_jobs(EditorState &state) -> void
{
    ImportState &import{state.import};
    for (const auto &job : import.jobs)
    {
        const auto progress{std::ranges::find(import.progress, job->row.id, &ImportProgress::id)};
        if (progress == import.progress.end())
        {
            continue;
        }
        if (job->job.is_done())
        {
            finish_job(state, *job, *progress);
        }
        else if (const f32 fraction{job->fraction}; fraction >= 0.f)
        {
            progress->fraction = fraction;
        }
    }
    std::erase_if(
        import.jobs,
        [&](const auto &job)
        {
            const auto progress{std::ranges::find(import.progress, job->row.id, &ImportProgress::id)};
            return progress == import.progress.end() || progress->state != ProgressState::running;
        });
}

auto update_choice(EditorState &state) -> void
{
    const auto choice{std::exchange(state.import.choice, std::nullopt)};
    if (!choice || choice->paths.empty() || !state.project || state.project->file != choice->project)
    {
        return;
    }
    switch (choice->type)
    {
        case ImportChoice::Type::files: open_import(state, choice->paths); break;
        case ImportChoice::Type::folder: static_cast<void>(set_import_folder(state, choice->paths.front())); break;
        case ImportChoice::Type::source:
            replace_source(state.import.window, choice->row, choice->source, choice->paths.front());
            break;
    }
}

}

auto find_group(const std::span<const std::string> groups, const LodGroupKey &key) -> std::optional<size_t>
{
    if (key.name.empty() && groups.size() == 1)
    {
        return 0;
    }
    u32 number{0};
    for (size_t i{0}; i < groups.size(); ++i)
    {
        if (groups[i] == key.name && number++ == key.number)
        {
            return i;
        }
    }
    return std::nullopt;
}

auto targets_of(const AssetLibrary &library, const ImportRow &row) -> std::vector<ImportTarget>
{
    if (row.state != RowState::ready || row.sources.empty())
    {
        return {};
    }
    return row.kind == AssetKind::mesh ? mesh_targets(library, row) : texture_targets(library, row);
}

auto other_half(const AssetLibrary &library, const LibraryAsset &asset) -> const LibraryAsset *
{
    const auto link{ibl_link_of(asset.info)};
    const LibraryAsset *const other{link ? library.find(link->other) : nullptr};
    const auto link_back{other != nullptr ? ibl_link_of(other->info) : std::nullopt};
    const bool is_pair{link && link_back && link_back->other == asset.info.guid && link_back->map != link->map};
    return is_pair ? other : nullptr;
}

auto kind_made_from(const std::filesystem::path &file) -> std::optional<AssetKind>
{
    const std::string extension{file_name_key(to_utf8(file.extension()))};
    constexpr std::array<std::string_view, 7> images{".BMP", ".PNG", ".JPG", ".JPEG", ".TGA", ".DDS", ".HDR"};
    if (extension == ".FBX")
    {
        return AssetKind::mesh;
    }
#if PRIMAL_PLATFORM_WINDOWS
    if (extension == ".TIF" || extension == ".TIFF")
    {
        return AssetKind::texture;
    }
#endif
    return std::ranges::contains(images, extension) ? std::optional{AssetKind::texture} : std::nullopt;
}

auto to_message(const tools::AssetImportError error) -> std::string_view
{
    switch (error)
    {
        case tools::AssetImportError::missing_source: return "The file isn't there.";
        case tools::AssetImportError::bad_source: return "The file can't be read.";
        case tools::AssetImportError::no_meshes: return "The file has no meshes.";
        case tools::AssetImportError::different_sizes: return "The images have different sizes.";
        case tools::AssetImportError::different_formats: return "The images have different formats.";
        case tools::AssetImportError::needs_six_images:
            return "A cube is made from six images, or from ones that are twice as wide as high.";
        case tools::AssetImportError::too_large: return "The image is too large.";
        case tools::AssetImportError::no_gpu: return "Prefiltering needs a GPU with Vulkan.";
        case tools::AssetImportError::processing: break;
    }
    return "The import failed. The log has the reason.";
}

auto open_import(EditorState &state, const std::span<const std::filesystem::path> files) -> void
{
    if (!state.project || is_behind_another(state))
    {
        return;
    }
    for (const std::filesystem::path &path : files)
    {
        std::error_code error{};
        const std::filesystem::path file{std::filesystem::absolute(path, error).lexically_normal()};
        const bool is_there_already{
            state.import.window.is_open &&
            std::ranges::any_of(
                state.import.window.rows,
                [&](const ImportRow &row) { return !row.reimport && std::ranges::contains(row.sources, file); })};
        if (std::filesystem::is_directory(file, error) || is_there_already)
        {
            continue;
        }
        show_window(state.import.window, *state.project);
        ImportRow &row{state.import.window.rows.emplace_back()};
        row.id = state.import.next_id++;
        row.kind = kind_made_from(file).value_or(AssetKind::texture);
        row.sources = {file};
        check_sources(row);
    }
}

auto open_reimport(EditorState &state, const std::string &path) -> bool
{
    if (!state.project || is_behind_another(state))
    {
        return false;
    }
    const AssetLibrary &library{state.assets.library};
    const LibraryAsset *asset{library.find_path(path)};
    if (asset == nullptr)
    {
        state.problem = to_message(FileError::missing_file);
        return false;
    }
    if (asset->problem && *asset->problem != FileError::outdated_asset)
    {
        state.problem = to_message(*asset->problem);
        return false;
    }
    if (const auto link{ibl_link_of(asset->info)}; link && link->map == tools::IblMap::diffuse)
    {
        asset = other_half(library, *asset);
        if (asset == nullptr)
        {
            state.problem = "The other map of this environment light is missing. Import its source again.";
            return false;
        }
    }
    if (asset->info.sources.empty())
    {
        state.problem = "The asset doesn't say which file it was made from.";
        return false;
    }
    state.problem.clear();
    show_window(state.import.window, *state.project);
    if (find_reimport(state.import.window, asset->path) != nullptr)
    {
        return true;
    }
    ImportRow &row{state.import.window.rows.emplace_back()};
    row.id = state.import.next_id++;
    row.kind = asset->info.kind;
    for (const std::string &source : asset->info.sources)
    {
        row.sources.push_back(source_file(state.project->file.parent_path(), source));
    }
    row.mesh = mesh_settings_of(asset->info);
    row.texture = texture_settings_of(asset->info);
    row.reimport = Reimport{.path = asset->path, .group = lod_group_of(asset->info)};
    check_sources(row);
    return true;
}

auto close_import_window(ImportWindow &window) -> void
{
    window = {};
}

auto find_clashes(const EditorState &state) -> std::vector<std::string>
{
    std::map<std::string, u32> counts;
    std::vector<std::string> clashes;
    const auto count{[&](const std::vector<ImportTarget> &targets)
                     {
                         for (const ImportTarget &target : targets)
                         {
                             if (++counts[file_name_key(target.path)] == 2)
                             {
                                 clashes.push_back(target.path);
                             }
                         }
                     }};
    for (const auto &job : state.import.jobs)
    {
        if (state.project && job->project == state.project->file)
        {
            count(job->targets);
        }
    }
    for (const ImportRow &row : state.import.window.rows)
    {
        count(targets_of(state.assets.library, row));
    }
    return clashes;
}

auto find_replaced(const EditorState &state) -> std::vector<std::string>
{
    std::vector<std::string> replaced;
    if (!state.project)
    {
        return replaced;
    }
    const std::filesystem::path content{content_folder(*state.project)};
    for (const ImportRow &row : state.import.window.rows)
    {
        for (const ImportTarget &target : targets_of(state.assets.library, row))
        {
            std::error_code error{};
            if (!target.is_own &&
                (target.is_there || std::filesystem::exists(content / path_from_utf8(target.path), error)))
            {
                replaced.push_back(target.path);
            }
        }
    }
    return replaced;
}

auto can_start_import(const EditorState &state) -> bool
{
    const ImportWindow &window{state.import.window};
    const auto is_scanning{[](const ImportRow &row)
                           {
                               return row.state == RowState::scanning ||
                                      (row.kind == AssetKind::mesh && row.state == RowState::ready &&
                                       row.scanned_coalesced != row.mesh.coalesce_meshes);
                           }};
    return window.is_open && state.project && window.project == state.project->file &&
           std::ranges::none_of(window.rows, is_scanning) &&
           std::ranges::contains(window.rows, RowState::ready, &ImportRow::state) && find_clashes(state).empty();
}

auto start_import(EditorState &state, const bool may_replace) -> bool
{
    ImportState &import{state.import};
    if (!state.project || !can_start_import(state))
    {
        return false;
    }
    if (!may_replace && !find_replaced(state).empty())
    {
        import.window.asks_to_replace = true;
        return false;
    }
    for (const ImportRow &row : import.window.rows)
    {
        std::vector<ImportTarget> targets{targets_of(state.assets.library, row)};
        if (targets.empty())
        {
            continue;
        }
        const auto &job{import.jobs.emplace_back(std::make_shared<ImportJob>())};
        job->row = row;
        job->targets = std::move(targets);
        job->project = state.project->file;
        job->content = content_folder(*state.project);
        job->tools = import.tools;
        if (const LibraryAsset *const half{half_to_trash(state.assets.library, row)})
        {
            job->half_to_trash = job->content / path_from_utf8(half->path);
        }
        import.progress.push_back({.id = row.id, .name = to_utf8(row.sources.front().filename())});
        job->job = BackgroundJob{[running = job.get()] { run(*running); }};
    }
    close_import_window(import.window);
    return true;
}

auto update_import(EditorState &state, const f32 seconds) -> void
{
    ImportState &import{state.import};
    if (import.window.is_open && (!state.project || import.window.project != state.project->file))
    {
        close_import_window(import.window);
    }
    update_choice(state);
    std::erase_if(
        import.scans,
        [&](const auto &scan)
        {
            const bool is_done{scan->job.is_done()};
            if (is_done)
            {
                collect_scan(import.window, *scan);
            }
            return is_done;
        });
    start_scans(import);

    constexpr f32 done_seconds{3.f};
    constexpr f32 failed_seconds{8.f};
    std::erase_if(
        import.progress,
        [&](ImportProgress &progress)
        {
            if (progress.state == ProgressState::running)
            {
                return false;
            }
            progress.seconds_since_end += seconds;
            return progress.seconds_since_end > (progress.state == ProgressState::done ? done_seconds : failed_seconds);
        });
    collect_jobs(state);
}

auto finish_imports(EditorState &state) -> void
{
    ImportState &import{state.import};
    while (!import.scans.empty() || !import.jobs.empty())
    {
        std::ranges::for_each(import.scans, [](const auto &scan) { scan->job.wait(); });
        std::ranges::for_each(import.jobs, [](const auto &job) { job->job.wait(); });
        update_import(state, 0.f);
    }
}

auto shutdown_import(EditorState &state) -> void
{
    finish_imports(state);
    tools::shutdown_content_tools();
}

}
