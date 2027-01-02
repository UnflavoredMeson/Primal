// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "SceneMeshes.h"

#include "AssetFile.h"
#include "AssetLibrary.h"
#include "BackgroundJob.h"
#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "EditorState.h"
#include "EngineAPI/RenderComponents.h"
#include "EnginePacking.h"
#include "PartComponents.h"
#include "PathText.h"
#include "ProjectAssets.h"
#include "Scene.h"

#include <algorithm>
#include <expected>
#include <set>
#include <utility>

namespace primal::editor::model
{

struct SceneMeshes::Reading
{
    std::filesystem::path file;
    std::expected<Asset, FileError> result{std::unexpected{FileError::cannot_read}};
    BackgroundJob job; // the last member: it uses the others
};

namespace
{

auto meshes_in(const Scene &scene) -> std::set<Guid>
{
    std::set<Guid> meshes;
    for (const Actor &actor : scene.actors)
    {
        for (const Part &part : actor.parts)
        {
            if (const Guid mesh{mesh_of(part)}; mesh.is_valid())
            {
                meshes.insert(mesh);
            }
        }
    }
    return meshes;
}

}

auto engine_mesh_loader() -> MeshLoader
{
    return {
        .create = [](const std::span<const u8> data)
        { return content::create_resource(data.data(), content::AssetType::mesh); },
        .destroy = [](const id::id_type mesh) { content::destroy_resource(mesh, content::AssetType::mesh); }};
}

SceneMeshes::SceneMeshes() noexcept
    : SceneMeshes{engine_mesh_loader()}
{
}

SceneMeshes::SceneMeshes(MeshLoader loader)
    : _loader{std::move(loader)}
{
}

// What is left belongs to a renderer that is gone.
SceneMeshes::~SceneMeshes() = default;

auto SceneMeshes::let_go(Entry &entry) -> void
{
    if (id::is_valid(entry.mesh.geometry))
    {
        _unused.push_back(entry.mesh.geometry);
    }
    entry.mesh = {};
}

auto SceneMeshes::take_result(const Guid &guid, Entry &entry) -> void
{
    const std::shared_ptr<Reading> reading{std::exchange(entry.reading, nullptr)};
    let_go(entry);
    entry.is_missing = true;
    if (!reading->result)
    {
        return; // it is logged
    }
    const std::vector<u8> &data{reading->result->data};
    const u32 submesh_count{tools::packed_submesh_count(data)};
    if (submesh_count == 0 || submesh_count > render::max_mesh_materials)
    {
        log::warning(
            log::Category::editor,
            "{} has {} submeshes in all its LODs, and only 1 to {} can be drawn. Coalesce its meshes when you import "
            "it.",
            to_utf8(reading->file),
            submesh_count,
            render::max_mesh_materials);
        return;
    }
    const id::id_type geometry{_loader.create(data)};
    if (!id::is_valid(geometry))
    {
        log::warning(log::Category::editor, "The renderer didn't take the mesh {}.", to_text(guid));
        return;
    }
    entry.mesh = {.geometry = geometry, .submesh_count = submesh_count};
    entry.is_missing = false;
}

auto SceneMeshes::update_entry(const EditorState &state, const Guid &guid, Entry &entry) -> void
{
    if (entry.reading)
    {
        if (!entry.reading->job.is_done())
        {
            return;
        }
        take_result(guid, entry);
    }
    const LibraryAsset *const asset{state.assets.library.find(guid)};
    if (asset == nullptr || asset->problem || asset->info.kind != AssetKind::mesh)
    {
        const bool is_library_behind{state.assets.scan || state.assets.is_scan_wanted};
        if (entry.is_missing || (asset == nullptr && is_library_behind))
        {
            return; // it may be there already, or still
        }
        let_go(entry);
        entry.is_missing = true;
        entry.version.reset();
        log::warning(log::Category::editor, "The project has no mesh {} that can be used.", to_text(guid));
        return;
    }
    const Version current{
        .file = state.assets.folder / path_from_utf8(asset->path), .time = asset->time, .size = asset->size};
    if (entry.version == current)
    {
        return;
    }
    entry.version = current;
    entry.is_missing = false;
    entry.reading = std::make_shared<Reading>();
    entry.reading->file = current.file;
    entry.reading->job =
        BackgroundJob{[reading = entry.reading.get()] { reading->result = read_asset(reading->file); }};
}

auto SceneMeshes::update(EditorState &state, const Scene *const scene) -> void
{
    std::erase_if(_dropped, [](const auto &reading) { return reading->job.is_done(); });
    const std::set<Guid> wanted{scene != nullptr ? meshes_in(*scene) : std::set<Guid>{}};
    for (auto it{_entries.begin()}; it != _entries.end();)
    {
        if (wanted.contains(it->first))
        {
            ++it;
            continue;
        }
        let_go(it->second);
        if (it->second.reading)
        {
            _dropped.push_back(std::move(it->second.reading));
        }
        it = _entries.erase(it);
    }
    state.meshes.clear();
    for (const Guid &guid : wanted)
    {
        Entry &entry{_entries[guid]};
        update_entry(state, guid, entry);
        if (!entry.is_missing)
        {
            state.meshes.emplace(guid, entry.mesh);
        }
    }
}

auto SceneMeshes::destroy_unused() -> void
{
    for (const id::id_type mesh : std::exchange(_unused, {}))
    {
        _loader.destroy(mesh);
    }
}

auto SceneMeshes::clear(EditorState &state) -> void
{
    for (auto &[guid, entry] : _entries)
    {
        let_go(entry);
    }
    _entries.clear();
    _dropped.clear();
    state.meshes.clear();
}

auto SceneMeshes::wait() -> void
{
    for (auto &[guid, entry] : _entries)
    {
        if (entry.reading)
        {
            entry.reading->job.wait();
        }
    }
}

}
