// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <json.hpp>

#include <expected>
#include <filesystem>

// JSON files of the editor. Nothing here throws: check a value's type before get<T>().
namespace primal::editor::model
{

enum class JsonError : u8
{
    missing_file,
    cannot_read,
    bad_format, // not JSON
    cannot_write,
};

[[nodiscard]] auto read_json(const std::filesystem::path &file) -> std::expected<nlohmann::json, JsonError>;
// Writes a new file next to it and renames that over it, so a crash or a full disk never leaves half a file. Makes the
// folder when it is missing.
[[nodiscard]] auto write_json(const std::filesystem::path &file, const nlohmann::json &value)
    -> std::expected<void, JsonError>;
// Renames an unreadable file to "<name>.bad" (an older one is replaced), so that the next write doesn't destroy it.
auto keep_bad_file(const std::filesystem::path &file) -> void;

}
