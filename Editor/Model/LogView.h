// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace primal::editor::model
{

// Only of the letters A to Z. True for an empty part.
[[nodiscard]] auto contains_ignoring_case(std::string_view text, std::string_view part) -> bool;

struct LogFilter
{
    std::array<bool, 4> levels{true, true, true, true}; // indexed by log::Level
    std::array<bool, std::to_underlying(log::Category::count)> categories{
        []
        {
            std::array<bool, std::to_underlying(log::Category::count)> all{};
            all.fill(true);
            return all;
        }()};
    std::string text; // a case-insensitive part of the message; empty shows all

    auto operator==(const LogFilter &) const -> bool = default;
};

// One line of a message: a list draws rows of one height, and a compiler's message has many lines.
struct LogRow
{
    log::Level level{log::Level::info};
    log::Category category{log::Category::core};
    std::string_view text;
    bool is_first{true}; // of its message
};

// The editor's copy of the log: what the engine's ring buffer had since the view was made, up to `capacity` messages.
class LogView
{
  public:
    static constexpr u32 capacity{10'000};

    // Reads the messages logged since the last call; returns how many came.
    auto update() -> u32;
    // Forgets every message; older ones never come back.
    auto clear() -> void;

    [[nodiscard]] auto messages() const -> std::span<const log::StoredMessage>
    {
        return _messages;
    }

    // The rows of the messages the filter shows, oldest first. Valid until the next update(), clear() or rows() call;
    // built again only when the messages or the filter changed.
    [[nodiscard]] auto rows(const LogFilter &filter) -> std::span<const LogRow>;

  private:
    std::vector<log::StoredMessage> _messages;
    std::vector<LogRow> _rows;
    LogFilter _rows_filter{};
    u64 _last_sequence{0};
    bool _are_rows_current{false};
};

}
