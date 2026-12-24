// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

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

// A window in the middle that blocks the others. Call it in every frame that it shows, and end_modal() only when it
// returns true. `size` in letters of the font's size; none fits it to its content. With `is_open` it has a close
// button, which sets that false.
[[nodiscard]] auto begin_modal(const char *title, math::v2 size = {}, bool *is_open = nullptr) -> bool;
auto end_modal(bool is_done) -> void;

// A scrolling region; call end_region() whatever it returns. `size` in letters of the font's size: 0 takes the rest of
// the panel, a negative one leaves that much of the rest.
auto begin_region(const char *id, math::v2 size = {}) -> bool;
auto end_region() -> void;
// Rows of one text line each; `row` is called only for those in view.
auto clipped_rows(u32 count, const std::function<void(u32)> &row) -> void;
// Scrolls the region to what was drawn last; is_scrolled_to_end() says whether it still is there (one frame later).
auto scroll_to_end() -> void;
[[nodiscard]] auto is_scrolled_to_end() -> bool;

}
