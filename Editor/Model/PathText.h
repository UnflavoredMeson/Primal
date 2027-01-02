// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include <filesystem>
#include <string>
#include <string_view>

// Paths as UTF-8 text. path::string() is the system code page on Windows, and throws for what it can't hold.
namespace primal::editor::model
{

[[nodiscard]] auto to_utf8(const std::filesystem::path &path) -> std::string;
// The same with '/' on every system, for files that move between them.
[[nodiscard]] auto to_portable_text(const std::filesystem::path &path) -> std::string;
[[nodiscard]] auto path_from_utf8(std::string_view text) -> std::filesystem::path;

}
