// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <string_view>

namespace primal::editor::model
{

// Why a project, scene or prefab file can't be read or written. The log has the details.
enum class FileError : u8
{
    missing_file,
    cannot_read,
    wrong_format,  // not JSON, or another kind of file
    old_project,   // XML of the WPF editor
    newer_version, // written by a later editor, whose data this one would lose
    bad_data,      // the right kind of file, with something in it that can't be
    outside_project,
    cannot_write,
};
// The message for the user.
[[nodiscard]] auto to_message(FileError error) -> std::string_view;

}
