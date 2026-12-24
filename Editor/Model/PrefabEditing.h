// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "EditorState.h"
#include "Edits.h"
#include "Guid.h"
#include "Scene.h"

// Editing a prefab: its actor alone in a scene that takes the place of the project's. The panels and the edits work
// there as in any other scene, with an undo history of its own. What belongs to the project's scenes is refused.
// The project's scenes wait in EditorState::prefab_session with their history, selection and cameras.
namespace primal::editor::model
{

[[nodiscard]] auto open_prefab(EditorState &state, const Guid &prefab) -> edit_result;
// Writes the prefab, and every instance in the project gets it. False when it can't; state.problem says why.
auto save_opened_prefab(EditorState &state) -> bool;
// Brings the project's scenes back, without saving. request() with ProjectAction::Type::close_prefab asks first.
auto close_prefab(EditorState &state) -> void;

// The one that is edited, or null.
[[nodiscard]] auto opened_prefab(const EditorState &state) -> const Prefab *;
[[nodiscard]] auto is_prefab_modified(const EditorState &state) -> bool;

// What the viewport shows: the active scene, or the prefab with a light that isn't part of it, for which `storage` is
// used. Null when there is none.
[[nodiscard]] auto scene_to_show(const EditorState &state, Scene &storage) -> const Scene *;

}
