// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"
#include "Process.h"

#include <expected>
#include <filesystem>

namespace primal::platform
{

// The user's documents folder (Linux: XDG's, else $HOME), and the folder for per-user settings (Windows: the roaming
// application data folder; Linux: $XDG_CONFIG_HOME when it is absolute, else $HOME/.config). Both absolute.
[[nodiscard]] PRIMAL_API auto documents_folder() -> std::filesystem::path;
[[nodiscard]] PRIMAL_API auto user_config_folder() -> std::filesystem::path;

// Marks a file or folder hidden where the file system has such a flag (Windows). Linux hides names starting with a dot.
PRIMAL_API auto set_hidden(const std::filesystem::path &path) -> void;

// Why move_to_trash() failed. Nothing was deleted in any of the cases.
enum class TrashError : u8
{
    not_found, // nothing at the path
    too_large, // the Recycle Bin would delete it for good instead: too large, or a drive without one (Windows)
    failed,    // the trash couldn't take it
};

// Moves a file or folder (with everything in it) to the user's trash: the freedesktop.org trash on Linux (the home
// trash, or the .Trash-<uid> folder of the file's own file system), the Recycle Bin on Windows. A symbolic link goes
// itself, not what it points to. Never deletes anything for good: when the trash can't take the item, it stays where it
// is.
[[nodiscard]] PRIMAL_API auto move_to_trash(const std::filesystem::path &path) -> std::expected<void, TrashError>;

// Opens the system's file manager on a folder, or on the folder holding a file (Windows: the item is selected in the
// folder holding it). Doesn't wait for it.
[[nodiscard]] PRIMAL_API auto show_in_file_manager(const std::filesystem::path &path)
    -> std::expected<void, ProcessError>;
}
