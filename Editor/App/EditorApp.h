// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

namespace primal::editor::app
{

// The editor from start to end; returns the program's exit code.
//   PRIMAL_GRAPHICS=vulkan|d3d12: the backend (the platform's default without it)
//   PRIMAL_EDITOR_SETTINGS=<folder>: instead of the per-user settings folder
//   PRIMAL_EDITOR_PROJECT=<file>: opens this project
//   PRIMAL_EDITOR_FRAMES=<n>: quit after n frames (scripts)
[[nodiscard]] auto run() -> int;

}
