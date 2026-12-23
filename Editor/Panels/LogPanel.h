// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"

namespace primal::editor::panels
{

// The log: the engine's messages with filters by level, category and text.
auto draw_log_panel(model::EditorState &state) -> void;

}
