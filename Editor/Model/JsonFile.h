// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "JsonError.h"

#include <json.hpp>

#include <expected>
#include <filesystem>
#include <optional>
#include <string>

// JSON files of the editor. Nothing here throws: check a value's type before get<T>().
namespace primal::editor::model
{

// Keeps the order of an object's keys, so that a file changes only where its data did.
using json_value = nlohmann::ordered_json;

// The f32 with as few digits as it needs: 0.1, not 0.10000000149011612.
[[nodiscard]] auto to_json(f32 value) -> json_value;
// Nothing when it isn't a number, or one that is too large.
[[nodiscard]] auto to_f32(const json_value &json) -> std::optional<f32>;

// The text of a file: objects and lists have a line for each entry, and a list of plain numbers has one line.
[[nodiscard]] auto to_file_text(const json_value &json) -> std::string;
// On one line.
[[nodiscard]] auto to_compact_text(const json_value &json) -> std::string;

[[nodiscard]] auto read_json(const std::filesystem::path &file) -> std::expected<json_value, JsonError>;
// Writes a new file next to it and renames that over it, so a crash or a full disk never leaves half a file. Makes the
// folder when it is missing.
[[nodiscard]] auto write_json(const std::filesystem::path &file, const json_value &value)
    -> std::expected<void, JsonError>;
// Renames an unreadable file to "<name>.bad" (an older one is replaced), so that the next write doesn't destroy it.
auto keep_bad_file(const std::filesystem::path &file) -> void;

}
