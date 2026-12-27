// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "ShownMesh.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace primal::editor::model
{

struct EditorState;
struct LibraryAsset;
struct Scene;

// How the bytes of an asset become a mesh that the renderer has.
struct MeshLoader
{
    std::function<id::id_type(std::span<const u8> data)> create; // an invalid id when that fails
    std::function<void(id::id_type)> destroy;
};
[[nodiscard]] auto engine_mesh_loader() -> MeshLoader;

// The renderer's copy of the meshes that the shown scene names: each one once, however many parts have it. The files
// are read in background jobs. A mesh whose file changed is read again and shows as before until then; one that can't
// be loaded isn't tried again until its file changes.
class SceneMeshes
{
  public:
    // For the engine's renderer. A constructor that could throw makes GCC warn about the program's other members.
    SceneMeshes() noexcept;
    explicit SceneMeshes(MeshLoader loader);
    ~SceneMeshes();
    SceneMeshes(const SceneMeshes &) = delete;
    auto operator=(const SceneMeshes &) -> SceneMeshes & = delete;
    SceneMeshes(SceneMeshes &&) = delete;
    auto operator=(SceneMeshes &&) -> SceneMeshes & = delete;

    // Once in each frame, before the SceneView is updated. Null: no mesh is needed. The result is EditorState::meshes.
    auto update(EditorState &state, const Scene *scene) -> void;
    // Destroys what the last update() or clear() let go. Call it after the graphics::scene::prepare() that no longer
    // uses it.
    auto destroy_unused() -> void;
    // Lets go of all meshes, and waits for the running jobs.
    auto clear(EditorState &state) -> void;
    // Until every mesh of the last update() was read, for tests. The next update() takes them.
    auto wait() -> void;

  private:
    struct Reading;
    // Names what is in a file, without looking into it.
    struct Version
    {
        std::filesystem::path file;
        std::filesystem::file_time_type time;
        u64 size{0};
        [[nodiscard]] auto operator==(const Version &) const -> bool = default;
    };
    struct Entry
    {
        std::optional<Version> version; // the one that was read last, or is being read
        std::shared_ptr<Reading> reading;
        ShownMesh mesh{};
        bool is_missing{false}; // or can't be loaded
    };

    auto update_entry(const EditorState &state, const Guid &guid, Entry &entry) -> void;
    auto take_result(const Guid &guid, Entry &entry) -> void;
    auto let_go(Entry &entry) -> void;

    MeshLoader _loader;
    std::map<Guid, Entry> _entries;
    std::vector<std::shared_ptr<Reading>> _dropped; // nobody wants the result, and the job still runs
    std::vector<id::id_type> _unused;
};

}
