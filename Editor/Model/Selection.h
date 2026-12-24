// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "Scene.h"

#include <string>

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
    Guid actor{};      // also the owner of the part or the behavior
    Guid part{};
    u32 behavior{0}; // its place in the actor's list

    [[nodiscard]] auto operator==(const Selection &) const -> bool = default;
};

[[nodiscard]] auto select_scene(std::string path) -> Selection;
[[nodiscard]] auto select_actor(const Guid &actor) -> Selection;
[[nodiscard]] auto select_part(const Guid &actor, const Guid &part) -> Selection;
[[nodiscard]] auto select_behavior(const Guid &actor, u32 index) -> Selection;

// The selected object and what it is in, until the next edit. All null when it isn't there.
struct Selected
{
    const ProjectScene *scene{nullptr};
    const Actor *actor{nullptr};
    const Part *part{nullptr};
    const Behavior *behavior{nullptr};
};
[[nodiscard]] auto resolve(const Project &project, const Selection &selection) -> Selected;
// The selection when it is there, else its actor when that is there, else none.
[[nodiscard]] auto closest_selection(const Project &project, const Selection &selection) -> Selection;

}
