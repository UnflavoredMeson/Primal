// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Edits.h"
#include "Guid.h"
#include "Scene.h"
#include "Utilities/MathTypes.h"

#include <expected>

// The edits with prefabs, see PrefabInstances.h. Edits.h refuses what an instance can't have of its own.
namespace primal::editor::model
{

// Writes the actor to a prefab of its name and makes it the first instance. References to its parts follow. What it
// refers to outside of itself isn't part of the prefab and stays on the instance, but its parts lose that. Undo gives
// the actor back and leaves the prefab.
[[nodiscard]] auto save_as_prefab(EditorState &state, const Guid &actor) -> std::expected<Guid, EditError>;
// Adds an instance to the active scene, and selects it. Without a position it is at the origin.
[[nodiscard]] auto add_instance(EditorState &state, const Guid &prefab, math::v3 position = {})
    -> std::expected<Guid, EditError>;
// Takes back everything that was set on the instance, but for its name, enabled state, position and attachment.
[[nodiscard]] auto revert_instance(EditorState &state, const Guid &actor) -> edit_result;
// Its root's rotation or scale follows the prefab again.
[[nodiscard]] auto revert_rotation(EditorState &state, const Guid &actor) -> edit_result;
[[nodiscard]] auto revert_scale(EditorState &state, const Guid &actor) -> edit_result;
// Makes it a normal actor that no longer follows the prefab.
[[nodiscard]] auto unpack_instance(EditorState &state, const Guid &actor) -> edit_result;

// Writes a changed prefab, and all instances in the project get it. This is no undo step: the steps before it stay,
// and undoing them doesn't bring the old prefab back.
[[nodiscard]] auto update_prefab(EditorState &state, Prefab prefab) -> edit_result;

}
