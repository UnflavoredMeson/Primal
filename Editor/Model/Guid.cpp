// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Guid.h"

#include <charconv>
#include <format>
#include <random>
#include <system_error>

namespace primal::editor::model
{

auto new_guid() -> Guid
{
    std::random_device device{};
    std::uniform_int_distribution<u64> bits{};
    // The bits that say "version 4, random" in RFC 9562.
    return {
        .high = (bits(device) & ~0xf000ull) | 0x4000ull, .low = (bits(device) & ~(0b11ull << 62)) | (0b10ull << 62)};
}

auto to_text(const Guid &guid) -> std::string
{
    return std::format(
        "{:08x}-{:04x}-{:04x}-{:04x}-{:012x}",
        guid.high >> 32,
        (guid.high >> 16) & 0xffff,
        guid.high & 0xffff,
        guid.low >> 48,
        guid.low & 0xffff'ffff'ffffull);
}

auto guid_from_text(const std::string_view text) -> std::optional<Guid>
{
    if (text.size() != 36)
    {
        return std::nullopt;
    }
    std::string digits;
    for (size_t i{0}; i < text.size(); ++i)
    {
        const bool is_dash_place{i == 8 || i == 13 || i == 18 || i == 23};
        if ((text[i] == '-') != is_dash_place)
        {
            return std::nullopt;
        }
        if (!is_dash_place)
        {
            digits += text[i];
        }
    }
    Guid guid{};
    const char *const middle{digits.data() + 16};
    const char *const end{digits.data() + digits.size()};
    const auto high{std::from_chars(digits.data(), middle, guid.high, 16)};
    const auto low{std::from_chars(middle, end, guid.low, 16)};
    if (high.ec != std::errc{} || high.ptr != middle || low.ec != std::errc{} || low.ptr != end)
    {
        return std::nullopt;
    }
    return guid;
}

}
