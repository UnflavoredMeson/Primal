// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"

namespace primal::editor::panels
{

// The editor's own panels and menu items (Registry.h).
auto register_editor_panels() -> void;

// One frame of the editor's window: the menu bar, the dock space and every open panel and the project browser.
auto draw_editor_ui(model::EditorState &state) -> void;

}
