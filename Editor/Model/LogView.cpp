// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "LogView.h"

#include <algorithm>
#include <cstddef>

namespace primal::editor::model
{
namespace
{

auto lower(const char c) -> char
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

auto contains_ignoring_case(const std::string_view text, const std::string_view part) -> bool
{
    return part.empty() ||
           !std::ranges::search(text, part, [](const char a, const char b) { return lower(a) == lower(b); }).empty();
}

}

auto LogView::update() -> u32
{
    const size_t before{_messages.size()};
    _last_sequence = log::read_recent(_last_sequence, _messages);
    const u32 added{static_cast<u32>(_messages.size() - before)};
    if (_messages.size() > capacity)
    {
        _messages.erase(
            _messages.begin(), _messages.begin() + static_cast<std::ptrdiff_t>(_messages.size() - capacity));
    }
    if (added > 0)
    {
        _are_rows_current = false;
    }
    return added;
}

auto LogView::clear() -> void
{
    _messages.clear();
    _are_rows_current = false;
}

auto LogView::rows(const LogFilter &filter) -> std::span<const LogRow>
{
    if (_are_rows_current && filter == _rows_filter)
    {
        return _rows;
    }
    _rows.clear();
    for (const log::StoredMessage &message : _messages)
    {
        if (!filter.levels[std::to_underlying(message.level)] ||
            !filter.categories[std::to_underlying(message.category)] ||
            !contains_ignoring_case(message.text, filter.text))
        {
            continue;
        }
        std::string_view rest{message.text};
        bool is_first{true};
        do
        {
            const size_t end{rest.find('\n')};
            _rows.push_back(
                {.level = message.level,
                 .category = message.category,
                 .text = rest.substr(0, end),
                 .is_first = is_first});
            rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
            is_first = false;
        } while (!rest.empty());
    }
    _rows_filter = filter;
    _are_rows_current = true;
    return _rows;
}

}
