// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include <string>
#include <string_view>

// Names of files and folders that mean the same on every system: projects move between them.
namespace primal::editor::model
{

// Without the spaces around it.
[[nodiscard]] auto trim(std::string_view text) -> std::string_view;
// Not allowed in a file name on Windows or Linux.
[[nodiscard]] auto is_forbidden_in_file_name(char c) -> bool;
// Windows opens a device for these names, with any extension and in any case.
[[nodiscard]] auto is_reserved_file_name(std::string_view name) -> bool;
// A file name that looks like the text. Empty only when the text is blank.
[[nodiscard]] auto file_name_from(std::string_view text) -> std::string;
// Whether Windows takes them for the same file. Only ASCII letters are compared without their case.
[[nodiscard]] auto is_same_file_name(std::string_view a, std::string_view b) -> bool;

}
