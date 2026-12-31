// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "FileFormat.h"

#include "Core/Log.h"
#include "PathText.h"

#include <format>
#include <fstream>
#include <string>
#include <utility>

namespace primal::editor::model
{
namespace
{

auto is_xml(const std::filesystem::path &file) -> bool
{
    std::ifstream stream{file, std::ios::binary};
    std::string start(64, '\0');
    stream.read(start.data(), static_cast<std::streamsize>(start.size()));
    start.resize(static_cast<size_t>(stream.gcount()));
    const size_t first{start.find_first_not_of("\xef\xbb\xbf \t\r\n")}; // the byte order mark too
    return first != std::string::npos && start[first] == '<';
}

}

auto to_message(const FileError error) -> std::string_view
{
    switch (error)
    {
        case FileError::missing_file: return "The file doesn't exist.";
        case FileError::cannot_read: return "The file can't be read.";
        case FileError::wrong_format: return "The file isn't one of this editor.";
        case FileError::old_project: return "The old WPF editor made this file. This editor can't open it.";
        case FileError::newer_version: return "The file was saved by a newer version of the editor.";
        case FileError::bad_data: return "The file's data is broken. The log says where.";
        case FileError::outside_project: return "The file is outside the project's folder.";
        case FileError::cannot_write: return "The project can't be saved. The log says why.";
        case FileError::outdated_asset: return "The engine's format changed. Import the asset again.";
    }
    return {};
}

auto check_format(const json_value &json, const std::string_view source, const FileFormat &format)
    -> std::expected<void, FileError>
{
    const auto fail{[&](const FileError error, const std::string_view reason)
                    {
                        log::warning(log::Category::editor, "{} can't be opened: {}.", source, reason);
                        return std::unexpected{error};
                    }};
    const auto name{json.is_object() ? json.find("format") : json.end()};
    if (name == json.end() || !name->is_string() || name->get_ref<const std::string &>() != format.name)
    {
        return fail(FileError::wrong_format, std::format("its format isn't {}", format.name));
    }
    const auto file_version{json.find("version")};
    if (file_version == json.end() || !file_version->is_number_integer() || *file_version < 1)
    {
        return fail(FileError::wrong_format, "it has no format version");
    }
    if (*file_version > format.version)
    {
        return fail(FileError::newer_version, "its format is newer than this editor");
    }
    return {};
}

auto check_format(const json_value &json, const std::string_view source, const FileFormat &format)
    -> std::expected<void, FileError>
{
    const auto fail{[&](const FileError error, const std::string_view reason)
                    {
                        log::warning(log::Category::editor, "{} can't be opened: {}.", source, reason);
                        return std::unexpected{error};
                    }};
    const auto name{json.is_object() ? json.find("format") : json.end()};
    if (name == json.end() || !name->is_string() || name->get_ref<const std::string &>() != format.name)
    {
        return fail(FileError::wrong_format, std::format("its format isn't {}", format.name));
    }
    const auto file_version{json.find("version")};
    if (file_version == json.end() || !file_version->is_number_integer() || *file_version < 1)
    {
        return fail(FileError::wrong_format, "it has no format version");
    }
    if (*file_version > format.version)
    {
        return fail(FileError::newer_version, "its format is newer than this editor");
    }
    return {};
}

auto read_format(const std::filesystem::path &file, const FileFormat &format) -> std::expected<json_value, FileError>
{
    const auto fail{[&](const FileError error, const std::string_view reason)
                    {
                        log::warning(log::Category::editor, "{} can't be opened: {}.", to_utf8(file), reason);
                        return std::unexpected{error};
                    }};
    auto json{read_json(file)};
    if (!json)
    {
        switch (json.error())
        {
            case JsonError::missing_file: return fail(FileError::missing_file, "it doesn't exist");
            case JsonError::bad_format:
                return is_xml(file) ? fail(FileError::old_project, "it is XML of the WPF editor")
                                    : std::unexpected{FileError::wrong_format};
            default: return std::unexpected{FileError::cannot_read};
        }
    }
    if (const auto checked{check_format(*json, to_utf8(file), format)}; !checked)
    {
        return std::unexpected{checked.error()};
    }
    return *std::move(json);
}

auto begin_format(const FileFormat &format) -> json_value
{
    return {{"format", format.name}, {"version", format.version}};
}

}
