// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "EngineAPI/GameEntity.h"
#include "Scene.h"

#include <optional>
#include <vector>

namespace primal::editor::model
{

// What a mesh part without a mesh is drawn with. The scene doesn't know it.
struct PlaceholderMesh
{
    id::id_type geometry{id::invalid_id};
    id::id_type material{id::invalid_id};
};

// The engine's side of the scene that the editor shows: an entity for each part, with its transform, mesh and lights.
// They follow the scene's data. No actor is made and no game code runs.
class SceneView
{
  public:
    SceneView() = default;
    ~SceneView();
    SceneView(const SceneView &) = delete;
    auto operator=(const SceneView &) -> SceneView & = delete;
    SceneView(SceneView &&) = delete;
    auto operator=(SceneView &&) -> SceneView & = delete;

    // Brings the entities in line with the scene; null: nothing is shown. Call it between frames, before the transforms
    // are updated. A scene that didn't change costs a comparison.
    auto update(const Scene *scene, const PlaceholderMesh &placeholder) -> void;
    // Removes the entities.
    auto clear() -> void;

    [[nodiscard]] auto entity_count() const -> u32
    {
        return static_cast<u32>(_nodes.size());
    }
    // Invalid when the part isn't shown.
    [[nodiscard]] auto entity_of(const Guid &part) const -> game_entity::Entity;
    // Those of the parts that are shown, in no particular order.
    [[nodiscard]] auto entities_of(std::vector<Guid> parts) const -> std::vector<id::id_type>;
    // Nothing for an entity that isn't one of the parts now, also when it was before.
    [[nodiscard]] auto part_of(id::id_type entity) const -> std::optional<Guid>;

  private:
    // What can't change without making the entities again.
    struct Node
    {
        Guid part;
        Guid parent;
        u32 components{0}; // a bit for each kind it has
        [[nodiscard]] auto operator==(const Node &) const -> bool = default;
    };

    [[nodiscard]] static auto nodes_of(const Scene &scene) -> std::vector<Node>;
    auto make_entities(const Scene &scene, const PlaceholderMesh &placeholder) -> void;
    auto change_entities(const Scene &scene, const PlaceholderMesh &placeholder) const -> void;

    Scene _shown;
    PlaceholderMesh _placeholder{};
    std::vector<Node> _nodes; // the parts of all actors, in the scene's order
    std::vector<game_entity::Entity> _entities;
};

}
