// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <filesystem>
#include <functional>
#include <string_view>

// The editor window's structure: the dock space, its panels, the menu bar and scrolling regions.
namespace primal::editor::ui
{

// Where ImGui keeps the panels' layout; an empty path keeps none. Call before the first frame.
auto set_layout_file(const std::filesystem::path &file) -> void;

// A dock space over the whole window, below the menu bar; returns its id. Call every frame, before the panels.
auto dock_space() -> u32;
// Docks two panels (by id) again: one in the middle, the other below it. Other panels leave the dock space's splits.
auto dock_default_layout(u32 dock_space_id, std::string_view center, std::string_view bottom) -> void;

// A dockable panel. Its id is `id`; the label may change. `is_flush`: no padding, for a panel that is one picture.
// Call end_panel() whatever it returns; false: it is hidden behind another tab or has no size.
[[nodiscard]] auto begin_panel(std::string_view label, std::string_view id, bool &is_open, bool is_flush = false)
    -> bool;
auto end_panel() -> void;

// Each end_*() below only when its begin_*() returned true.
[[nodiscard]] auto begin_menu_bar() -> bool;
auto end_menu_bar() -> void;
[[nodiscard]] auto begin_menu(const char *label) -> bool;
auto end_menu() -> void;
[[nodiscard]] auto menu_item(const char *label) -> bool;
// An item with a check mark; choosing it toggles `is_checked`.
auto menu_item(const char *label, bool &is_checked) -> bool;

// A scrolling region in the rest of the panel; call end_region() whatever it returns.
auto begin_region(const char *id) -> bool;
auto end_region() -> void;
// Rows of one text line each; `row` is called only for those in view.
auto clipped_rows(u32 count, const std::function<void(u32)> &row) -> void;
// Scrolls the region to what was drawn last; is_scrolled_to_end() says whether it still is there (one frame later).
auto scroll_to_end() -> void;
[[nodiscard]] auto is_scrolled_to_end() -> bool;

}
