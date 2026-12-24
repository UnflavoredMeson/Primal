// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"

namespace primal::editor::panels
{

// The details panel: everything about the selected scene, actor, part or behavior that can be changed.
auto draw_details(model::EditorState &state) -> void;

}
