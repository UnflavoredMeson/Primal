// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ImportJobs.h"

#include "AssetFile.h"
#include "AssetImport.h"
#include "Core/Log.h"
#include "PathText.h"
#include "PendingFile.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <span>
#include <system_error>
#include <utility>

namespace primal::editor::model
{
namespace
{

// The new content of the assets, written beside them until all are made.
class Output
{
  public:
    explicit Output(const ImportJob &job)
        : _job{job}
    {
        _files.reserve(job.targets.size());
        for (const std::filesystem::path &source : job.row.sources)
        {
            _sources.push_back(source_text(job.project.parent_path(), source));
        }
    }

    // An existing asset keeps its GUID, for the scenes that use it.
    [[nodiscard]] auto guid_for(const ImportTarget &target) const -> Guid
    {
        const std::filesystem::path file{file_of(target)};
        if (std::error_code error{}; !std::filesystem::exists(file, error))
        {
            return new_guid();
        }
        const auto head{read_asset_head(file)};
        return head ? head->info.guid : new_guid();
    }

    [[nodiscard]] auto add(
        const ImportTarget &target,
        const Guid &guid,
        json_value settings,
        const std::span<const u8> data) -> bool
    {
        const AssetInfo info{.guid = guid, .kind = _job.row.kind, .sources = _sources, .settings = std::move(settings)};
        const std::string start{asset_file_start(info, data.size())};
        auto file{PendingFile::write(file_of(target), {std::as_bytes(std::span{start}), std::as_bytes(data)})};
        if (!file)
        {
            return false;
        }
        _files.push_back(*std::move(file));
        return true;
    }

    [[nodiscard]] auto commit() -> bool
    {
        return PendingFile::commit_all(_files);
    }

  private:
    [[nodiscard]] auto file_of(const ImportTarget &target) const -> std::filesystem::path
    {
        return _job.content / path_from_utf8(target.path);
    }

    const ImportJob &_job;
    std::vector<std::string> _sources;
    std::vector<PendingFile> _files;
};

constexpr std::string_view cannot_write{"The asset can't be written. The log has the reason."};

// These return why it failed, or nothing.
auto import_meshes(ImportJob &job, Output &output) -> std::string
{
    Progression progress{
        [&job](const u32 value, const u32 max_value)
        { job.fraction = max_value == 0 ? 0.f : static_cast<f32>(value) / static_cast<f32>(max_value); }};
    const auto scene{tools::import_fbx(job.row.sources.front(), geometry_settings(job.row.mesh), &progress)};
    if (!scene)
    {
        return std::string{to_message(scene.error())};
    }
    std::vector<std::string> names;
    names.reserve(scene->lod_groups.size());
    for (const tools::LodGroup &group : scene->lod_groups)
    {
        names.push_back(group.name);
    }
    for (const ImportTarget &target : job.targets)
    {
        const auto index{find_group(names, target.group)};
        if (!index)
        {
            return std::format("The file doesn't have \"{}\" any more.", target.group.name);
        }
        const auto data{tools::pack_mesh(scene->lod_groups[*index])};
        if (!data)
        {
            return std::string{to_message(data.error())};
        }
        if (!output.add(target, output.guid_for(target), settings_json(job.row.mesh, target.group), *data))
        {
            return std::string{cannot_write};
        }
    }
    return {};
}

auto import_light(const ImportJob &job, Output &output) -> std::string
{
    const auto import_map{job.tools.import_ibl_map != nullptr ? job.tools.import_ibl_map : &tools::import_ibl_map};
    std::vector<Guid> guids;
    guids.reserve(job.targets.size());
    for (const ImportTarget &target : job.targets)
    {
        const Guid guid{output.guid_for(target)};
        guids.push_back(std::ranges::contains(guids, guid) ? new_guid() : guid);
    }
    for (size_t i{0}; i < job.targets.size(); ++i)
    {
        const ImportTarget &target{job.targets[i]};
        const auto data{import_map(job.row.sources, target.map, job.row.texture.mirror_cubemap)};
        if (!data)
        {
            return std::string{to_message(data.error())};
        }
        const IblLink link{.map = target.map, .other = guids[job.targets.size() - 1 - i]};
        if (!output.add(target, guids[i], settings_json(job.row.texture, link), *data))
        {
            return std::string{cannot_write};
        }
    }
    return {};
}

auto import_texture(const ImportJob &job, Output &output) -> std::string
{
    const TextureImportSettings &settings{job.row.texture};
    if (is_environment_light(settings))
    {
        return import_light(job, output);
    }
    const auto data{tools::import_image(
        {.sources = job.row.sources,
         .shape = settings.shape,
         .format = settings.format,
         .color_space = settings.color_space,
         .normal_map = settings.is_normal_map,
         .mip_levels = settings.mip_levels,
         .alpha_threshold = settings.alpha_threshold,
         .cubemap_size = settings.cubemap_size,
         .mirror_cubemap = settings.mirror_cubemap})};
    if (!data)
    {
        return std::string{to_message(data.error())};
    }
    const ImportTarget &target{job.targets.front()};
    const bool is_added{output.add(target, output.guid_for(target), settings_json(settings, std::nullopt), *data)};
    return is_added ? std::string{} : std::string{cannot_write};
}

}

auto geometry_settings(const MeshImportSettings &settings) -> tools::GeometryImportSettings
{
    return {
        .smoothing_angle = settings.smoothing_angle,
        .calculate_normals = static_cast<u8>(settings.calculate_normals),
        .calculate_tangents = static_cast<u8>(settings.calculate_tangents),
        .reverse_handedness = static_cast<u8>(settings.reverse_handedness),
        .import_embedded_textures = 0,
        .import_animations = 0,
        .coalesce_meshes = static_cast<u8>(settings.coalesce_meshes)};
}

auto run(ImportScan &scan) -> void
{
    scan.groups = tools::list_lod_groups(scan.source, geometry_settings(scan.settings));
}

auto run(ImportJob &job) -> void
{
    Output output{job};
    job.problem = job.row.kind == AssetKind::mesh ? import_meshes(job, output) : import_texture(job, output);
    if (job.problem.empty() && !output.commit())
    {
        job.problem = cannot_write;
    }
}

}
