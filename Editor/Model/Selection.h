// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "Scene.h"

#include <span>
#include <string>
#include <vector>

// What is selected. The panels show it and change it, and keep no selection of their own.
namespace primal::editor::model
{

struct Project;
struct ProjectScene;

enum class SelectionKind : u8
{
    none,
    scene,
    actor,
    part,
    behavior,
};

// By identity, not by pointer: every edit may move the objects. Actors are those of the active scene.
struct Selection
{
    SelectionKind kind{SelectionKind::none};
    std::string scene; // its path in the project
    Guid actor{};      // also the owner of the part or the behavior; of several actors the main one
    Guid part{};
    u32 behavior{0};          // its place in the actor's list
    std::vector<Guid> others; // the actors that are selected with `actor`, in the order they were chosen

    [[nodiscard]] auto operator==(const Selection &) const -> bool = default;
};

[[nodiscard]] auto select_scene(std::string path) -> Selection;
[[nodiscard]] auto select_actor(const Guid &actor) -> Selection;
// The last one is the main one. None: nothing is selected.
[[nodiscard]] auto select_actors(std::span<const Guid> actors) -> Selection;
[[nodiscard]] auto select_part(const Guid &actor, const Guid &part) -> Selection;
[[nodiscard]] auto select_behavior(const Guid &actor, u32 index) -> Selection;

// The selected actors, the main one last. None when something else is selected, also a part of an actor.
[[nodiscard]] auto selected_actors(const Selection &selection) -> std::vector<Guid>;
// Whether the object that `one` names is selected, alone or with others.
[[nodiscard]] auto contains(const Selection &selection, const Selection &one) -> bool;
// The selection with the actor as the main one, or without it when it was selected. A selected object that isn't an
// actor makes place for it.
[[nodiscard]] auto toggled(const Selection &selection, const Guid &actor) -> Selection;

// The selected object, of several the main one, and what it is in, until the next edit. All null when it isn't there.
struct Selected
{
    const ProjectScene *scene{nullptr};
    const Actor *actor{nullptr};
    const Part *part{nullptr};
    const Behavior *behavior{nullptr};
};
[[nodiscard]] auto resolve(const Project &project, const Selection &selection) -> Selected;
// What is left of the selection: the actors that are there, or the object, else its actor when that is there, else
// none.
[[nodiscard]] auto closest_selection(const Project &project, const Selection &selection) -> Selection;

}
