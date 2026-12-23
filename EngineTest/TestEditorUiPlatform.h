// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Platform/Window.h"

// The "Platform" window of the editor UI test: the services that only a person can check, one button each (file
// dialogs, the trash, the file manager, a program and its output), and the question before the window closes.
namespace platform_panel
{

auto draw(primal::platform::Window window) -> void;

// The user asked to close the window: the next draw() asks back.
auto ask_to_close() -> void;

// Ends a program that still runs.
auto shutdown() -> void;
}
