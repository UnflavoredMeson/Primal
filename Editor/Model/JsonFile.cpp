// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "JsonFile.h"

#include "Core/Log.h"
#include "PathText.h"

#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace primal::editor::model
{

auto read_json(const std::filesystem::path &file) -> std::expected<nlohmann::json, JsonError>
{
    std::error_code error{};
    if (!std::filesystem::exists(file, error))
    {
        return std::unexpected{JsonError::missing_file};
    }
    std::ifstream stream{file, std::ios::binary};
    const std::string text{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    if (!stream.is_open() || stream.bad())
    {
        log::warning(log::Category::editor, "{} can't be read.", to_utf8(file));
        return std::unexpected{JsonError::cannot_read};
    }
    nlohmann::json value = nlohmann::json::parse(text, nullptr, false); // braces would make an array of it
    if (value.is_discarded())
    {
        log::warning(log::Category::editor, "{} isn't valid JSON.", to_utf8(file));
        return std::unexpected{JsonError::bad_format};
    }
    return value;
}

auto write_json(const std::filesystem::path &file, const nlohmann::json &value) -> std::expected<void, JsonError>
{
    std::error_code error{};
    std::filesystem::create_directories(file.parent_path(), error);
    std::filesystem::path temporary{file};
    temporary += ".tmp";
    {
        std::ofstream stream{temporary, std::ios::binary | std::ios::trunc};
        stream << value.dump(4, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
        stream.close();
        if (!stream)
        {
            log::error(log::Category::editor, "{} can't be written.", to_utf8(temporary));
            std::filesystem::remove(temporary, error);
            return std::unexpected{JsonError::cannot_write};
        }
    }
    std::filesystem::rename(temporary, file, error);
    if (error)
    {
        log::error(log::Category::editor, "{} can't be replaced (error {}).", to_utf8(file), error.value());
        std::filesystem::remove(temporary, error);
        return std::unexpected{JsonError::cannot_write};
    }
    return {};
}

auto keep_bad_file(const std::filesystem::path &file) -> void
{
    std::filesystem::path backup{file};
    backup += ".bad";
    std::error_code error{};
    std::filesystem::rename(file, backup, error);
    if (!error)
    {
        log::warning(log::Category::editor, "The unreadable file is kept as {}.", to_utf8(backup));
    }
}

}
