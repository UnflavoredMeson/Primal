// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"

namespace primal::editor::panels
{

// A dialog for FBX files and images; the import window opens with them.
auto choose_files_to_import(model::EditorState &state) -> void;
// The files to import with their settings, over the other panels. Nothing when it is closed.
auto draw_import_window(model::EditorState &state) -> void;

// A bar for each import that runs, and those that ended a moment ago.
auto draw_import_progress(const model::EditorState &state) -> void;
// All of them in one, for the menu bar.
auto draw_import_summary(const model::EditorState &state) -> void;

}
