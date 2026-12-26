// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "FileError.h"
#include "JsonFile.h"

#include <expected>
#include <filesystem>
#include <string_view>

// What the project, scene and prefab files have in common: JSON whose first keys say what it is and in which version.
namespace primal::editor::model
{

struct FileFormat
{
    std::string_view name;
    s64 version; // the newest one, which is the one written
};

// Reads a file and checks its format and version. The failure is logged.
[[nodiscard]] auto read_format(const std::filesystem::path &file, const FileFormat &format)
    -> std::expected<json_value, FileError>;
// The same for JSON that was read already. `source` is for the log.
[[nodiscard]] auto check_format(const json_value &json, std::string_view source, const FileFormat &format)
    -> std::expected<void, FileError>;
// The object to fill and write.
[[nodiscard]] auto begin_format(const FileFormat &format) -> json_value;

}
