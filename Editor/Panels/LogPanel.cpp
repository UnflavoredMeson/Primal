// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "LogPanel.h"

#include "Layout.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <format>
#include <string>
#include <utility>

namespace primal::editor::panels
{
namespace
{

auto color_of(const log::Level level) -> ui::Color
{
    switch (level)
    {
        case log::Level::debug: return ui::Color::disabled;
        case log::Level::info: return ui::Color::text;
        case log::Level::warning: return ui::Color::warning;
        case log::Level::error: return ui::Color::error;
    }
    return ui::Color::text;
}

auto draw_toolbar(model::EditorState &state) -> void
{
    struct LevelButton
    {
        log::Level level;
        const char *label;
        const char *tooltip;
    };
    constexpr LevelButton buttons[]{
        {.level = log::Level::debug, .label = ICON_LC_BUG "##debug", .tooltip = "Debug messages"},
        {.level = log::Level::info, .label = ICON_LC_INFO "##info", .tooltip = "Information"},
        {.level = log::Level::warning, .label = ICON_LC_TRIANGLE_ALERT "##warning", .tooltip = "Warnings"},
        {.level = log::Level::error, .label = ICON_LC_CIRCLE_X "##error", .tooltip = "Errors"},
    };
    model::LogFilter &filter{state.log_filter};
    for (const LevelButton &button : buttons)
    {
        static_cast<void>(
            ui::toggle_button(button.label, filter.levels[std::to_underlying(button.level)], button.tooltip));
        ui::same_line();
    }
    if (ui::begin_dropdown("##categories", ICON_LC_FILTER " Categories", 10.f))
    {
        for (u32 i{0}; i < filter.categories.size(); ++i)
        {
            const std::string name{log::to_string(static_cast<log::Category>(i))};
            static_cast<void>(ui::checkbox(name.c_str(), filter.categories[i]));
        }
        ui::end_dropdown();
    }
    ui::same_line();
    static_cast<void>(ui::live_text_field("##search", filter.text, "Search", 14.f));
    ui::same_line();
    if (ui::icon_button(ICON_LC_TRASH_2 "##clear", "Clear"))
    {
        state.log.clear();
    }
    ui::same_line();
    static_cast<void>(
        ui::toggle_button(ICON_LC_ARROW_DOWN_TO_LINE "##follow", state.log_follows_end, "Follow new messages"));
}

}

auto draw_log_panel(model::EditorState &state) -> void
{
    const bool was_following{state.log_follows_end};
    draw_toolbar(state);
    ui::separator();
    if (ui::begin_region("##messages"))
    {
        // The last frame scrolled to the end: not being there now means that the user scrolled up.
        if (was_following && state.log_follows_end && !ui::is_scrolled_to_end())
        {
            state.log_follows_end = false;
        }
        const auto rows{state.log.rows(state.log_filter)};
        ui::clipped_rows(
            static_cast<u32>(rows.size()),
            [&rows](const u32 index)
            {
                const model::LogRow &row{rows[index]};
                const std::string text{
                    row.is_first ? std::format("[{}] {}", log::to_string(row.category), row.text)
                                 : std::format("    {}", row.text)};
                ui::text(color_of(row.level), text);
            });
        if (state.log_follows_end)
        {
            ui::scroll_to_end();
        }
    }
    ui::end_region();
}

}
