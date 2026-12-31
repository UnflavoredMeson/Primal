// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Guid.h"
#include "Scene.h"

#include <optional>
#include <span>
#include <vector>

// Copies of actors that refer to each other. A copy is made in two steps, since a scene can change in between, or be
// another one: the actors are taken as they are, and later get GUIDs of their own for the scene they go to.
namespace primal::editor::model
{

struct CopiedActor
{
    Actor actor{}; // as it was, with its own GUIDs
    // Where the root was in the world, when the actor hung on something: that may not be there later.
    std::optional<Transform> world;
};

// The actors in the order of the scene, each once. Those that aren't there are left out.
[[nodiscard]] auto take_actors(const Scene &scene, std::span<const Guid> actors) -> std::vector<CopiedActor>;

// New actors for the scene, in the order of `copied`. References and attachments among them follow the copies. Those to
// others stay when the scene has them: else a reference becomes empty, with a warning, and the actor hangs on nothing
// and keeps its place in the world. Names are made unique.
//
// Nobody can say which part of a missing prefab is which in another instance. What hangs on one or refers to it stays
// with the original.
[[nodiscard]] auto make_copies(std::span<const CopiedActor> copied, const Scene &scene, std::span<const Prefab> prefabs)
    -> std::vector<Actor>;

}
