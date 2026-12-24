// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Window.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace primal::platform
{

// A file type for the open dialogs: its name and its extensions, ';'-separated, without dots ("primal", "png;jpg"), or
// "*" for every file. UTF-8.
struct FileFilter
{
    const char *name{nullptr};
    const char *pattern{nullptr};
};

// The chosen path, or nothing when the dialog was cancelled or failed.
using file_dialog_callback = std::function<void(std::optional<std::filesystem::path>)>;
// The chosen paths, empty when the dialog was cancelled or failed.
using files_dialog_callback = std::function<void(std::vector<std::filesystem::path>)>;

// The system's dialogs, called from the main thread. The callback runs on the main thread too: on Linux inside a later
// pump_events(), on Windows before the function returns (the dialog blocks). `start` is the folder the dialog opens in;
// empty lets the system choose. A default Window opens the dialog without a parent.
PRIMAL_API auto show_open_file_dialog(
    Window parent,
    std::span<const FileFilter> filters,
    const std::filesystem::path &start,
    file_dialog_callback callback) -> void;
// The user may choose several files.
PRIMAL_API auto show_open_files_dialog(
    Window parent,
    std::span<const FileFilter> filters,
    const std::filesystem::path &start,
    files_dialog_callback callback) -> void;
PRIMAL_API auto show_choose_folder_dialog(
    Window parent,
    const std::filesystem::path &start,
    file_dialog_callback callback) -> void;
}
