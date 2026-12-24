// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"

namespace primal::editor::panels
{

// The "Projects" window while the browser shows: open a recent project or another file, or make a new one from a
// template. It can be closed only while a project is open. With it, the prompt about unsaved changes.
auto draw_project_browser(model::EditorState &state) -> void;

}
