// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"

// The outliner: the project's scenes, and the active one's actors with their parts and behaviors.
namespace primal::editor::panels
{

auto draw_outliner(model::EditorState &state) -> void;

// The menu's actions on what is selected.
auto start_rename(model::EditorState &state) -> void;
[[nodiscard]] auto can_rename_selected(const model::EditorState &state) -> bool;
// Adds a scene and lets the user type its name.
auto add_new_scene(model::EditorState &state) -> void;
// Copies of actors, through the system's clipboard except for duplicate_selected().
[[nodiscard]] auto can_copy_selected(const model::EditorState &state) -> bool;
[[nodiscard]] auto can_paste(const model::EditorState &state) -> bool;
auto duplicate_selected(model::EditorState &state) -> void;
auto copy_selected(model::EditorState &state) -> void;
auto cut_selected(model::EditorState &state) -> void;
auto paste(model::EditorState &state) -> void;

}
