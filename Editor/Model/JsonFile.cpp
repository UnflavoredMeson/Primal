// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "JsonFile.h"

#include "Core/Log.h"
#include "PathText.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <system_error>

namespace primal::editor::model
{
namespace
{

// The closest f32, or nothing beyond the largest one. A cast alone is undefined for what lies past that, and the short
// text of the largest f32 (3.4028235e+38) does by a little.
auto closest_f32(const double number) -> std::optional<f32>
{
    constexpr f32 largest{std::numeric_limits<f32>::max()};
    constexpr double half_step{0x1p103}; // to where the next f32 would be
    const double size{std::abs(number)};
    if (!(size < static_cast<double>(largest) + half_step))
    {
        return std::nullopt;
    }
    return size > static_cast<double>(largest) ? std::copysign(largest, static_cast<f32>(number > 0. ? 1 : -1))
                                               : static_cast<f32>(number);
}

auto scalar_text(const json_value &json) -> std::string
{
    if (!json.is_number_float())
    {
        return json.dump(-1, ' ', false, json_value::error_handler_t::replace);
    }
    std::array<char, 32> digits{};
    const auto [end, error]{std::to_chars(digits.data(), digits.data() + digits.size(), json.get<double>())};
    std::string text{digits.data(), end};
    // Without a point it would be an integer when it is read again.
    if (text.find_first_of(".e") == std::string::npos)
    {
        text += ".0";
    }
    return text;
}

// With an indent, or on one line without.
auto append_text(const json_value &json, const std::optional<u32> indent, std::string &text) -> void
{
    if (!json.is_structured())
    {
        text += scalar_text(json);
        return;
    }
    const bool is_short{
        json.empty() ||
        (json.is_array() &&
         std::ranges::all_of(json, [](const json_value &entry) { return entry.is_number() || entry.is_boolean(); }))};
    const std::optional<u32> inner{indent && !is_short ? std::optional{*indent + 4} : std::nullopt};
    const auto new_line{[&text](const u32 spaces) { text.append(1, '\n').append(spaces, ' '); }};
    text += json.is_array() ? '[' : '{';
    bool is_first{true};
    for (const auto &[key, value] : json.items())
    {
        if (!is_first)
        {
            text += inner ? "," : ", ";
        }
        is_first = false;
        if (inner)
        {
            new_line(*inner);
        }
        if (json.is_object())
        {
            text += scalar_text(json_value(key)) + ": ";
        }
        append_text(value, inner, text);
    }
    if (inner)
    {
        new_line(*indent);
    }
    text += json.is_array() ? ']' : '}';
}

}

auto to_json(const f32 value) -> json_value
{
    if (!std::isfinite(value))
    {
        return nullptr;
    }
    std::array<char, 32> digits{};
    const char *const end{std::to_chars(digits.data(), digits.data() + digits.size(), value).ptr};
    double number{0.};
    std::from_chars(digits.data(), end, number);
    return closest_f32(number) == value ? number : static_cast<double>(value);
}

auto to_f32(const json_value &json) -> std::optional<f32>
{
    if (!json.is_number())
    {
        return std::nullopt;
    }
    return closest_f32(json.get<double>());
}

auto to_file_text(const json_value &json) -> std::string
{
    std::string text;
    append_text(json, 0, text);
    return text;
}

auto to_compact_text(const json_value &json) -> std::string
{
    std::string text;
    append_text(json, std::nullopt, text);
    return text;
}

auto read_json(const std::filesystem::path &file) -> std::expected<json_value, JsonError>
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
    json_value value = json_value::parse(text, nullptr, false); // braces would make an array of it
    if (value.is_discarded())
    {
        log::warning(log::Category::editor, "{} isn't valid JSON.", to_utf8(file));
        return std::unexpected{JsonError::bad_format};
    }
    return value;
}

auto write_json(const std::filesystem::path &file, const json_value &value) -> std::expected<void, JsonError>
{
    std::error_code error{};
    std::filesystem::create_directories(file.parent_path(), error);
    std::filesystem::path temporary{file};
    temporary += ".tmp";
    {
        std::ofstream stream{temporary, std::ios::binary | std::ios::trunc};
        stream << to_file_text(value) << '\n';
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
