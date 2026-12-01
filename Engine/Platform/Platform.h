// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Window.h"

namespace primal::platform
{

struct WindowInitInfo;

auto create_window(const WindowInitInfo *const init_info = nullptr) -> Window;
auto remove_window(WindowId id) -> void;
auto set_current_directory_to_executable_path() -> bool;
}
