// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Window.h"

struct SDL_Window;

// What the Linux platform files share. Not for the rest of the engine.
namespace primal::platform
{

// The SDL window behind a window, or nullptr when it isn't valid or was removed.
[[nodiscard]] auto sdl_window_of(Window window) -> SDL_Window *;

// Runs the callbacks of the file dialogs that were answered. Called by pump_events().
auto run_finished_dialogs() -> void;
}
