// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Window.h"

#include <filesystem>

namespace primal::platform
{

struct WindowInitInfo;

PRIMAL_API auto create_window(const WindowInitInfo *const init_info = nullptr) -> Window;
PRIMAL_API auto remove_window(WindowId id) -> void;
[[nodiscard]] PRIMAL_API auto executable_directory() -> std::filesystem::path;
PRIMAL_API auto set_current_directory_to_executable_path() -> bool;
}
