// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "FileNames.h"

#include <algorithm>
#include <array>

namespace primal::editor::model
{
namespace
{

auto to_upper(const char c) -> char
{
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

}

auto trim(std::string_view text) -> std::string_view
{
    constexpr std::string_view spaces{" \t\r\n"};
    const size_t first{text.find_first_not_of(spaces)};
    if (first == std::string_view::npos)
    {
        return {};
    }
    text.remove_prefix(first);
    return text.substr(0, text.find_last_not_of(spaces) + 1);
}

auto is_forbidden_in_file_name(const char c) -> bool
{
    constexpr std::string_view forbidden{"<>:\"/\\|?*"};
    const auto code{static_cast<unsigned char>(c)};
    return code < 0x20 || code == 0x7f || forbidden.contains(c);
}

auto is_reserved_file_name(const std::string_view name) -> bool
{
    std::string base{trim(name.substr(0, name.find('.')))};
    std::ranges::transform(base, base.begin(), to_upper);
    constexpr std::array<std::string_view, 6> devices{"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"};
    if (std::ranges::contains(devices, base))
    {
        return true;
    }
    return base.size() == 4 && (base.starts_with("COM") || base.starts_with("LPT")) && base[3] >= '1' && base[3] <= '9';
}

auto file_name_from(const std::string_view text) -> std::string
{
    std::string name{trim(text)};
    std::ranges::replace_if(name, is_forbidden_in_file_name, '_');
    if (name.ends_with('.')) // Windows drops it
    {
        name.back() = '_';
    }
    return is_reserved_file_name(name) ? '_' + name : name;
}

auto is_same_file_name(const std::string_view a, const std::string_view b) -> bool
{
    return std::ranges::equal(a, b, {}, to_upper, to_upper);
}

auto file_name_key(const std::string_view name) -> std::string
{
    std::string key{name};
    std::ranges::transform(key, key.begin(), to_upper);
    return key;
}

}
