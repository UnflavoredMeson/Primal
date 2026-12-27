// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

// The editor window's structure: the dock space, its panels, the menu bar and scrolling regions.
namespace primal::editor::ui
{

// Where ImGui keeps the panels' layout; an empty path keeps none. Call before the first frame.
auto set_layout_file(const std::filesystem::path &file) -> void;

// A dock space over the whole window, below the menu bar; returns its id. Call every frame, before the panels.
auto dock_space() -> u32;
// The panels (by id) of the layout at the first start: two in a column at the right, the others at its left.
struct DefaultLayout
{
    std::string_view center;
    std::string_view bottom;
    std::string_view bottom_behind; // a tab beside it
    std::string_view right_top;
    std::string_view right_bottom;
};
// Docks them again. Other panels leave the dock space's splits.
auto dock_default_layout(u32 dock_space_id, const DefaultLayout &layout) -> void;
// Whether the layout file, or the user since, has a place for the panel. Right after the frame's start.
[[nodiscard]] auto has_place(std::string_view panel_id) -> bool;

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
// `shortcut` is only shown, see is_shortcut_pressed().
[[nodiscard]] auto menu_item(const char *label, const char *shortcut = nullptr, bool is_enabled = true) -> bool;
// An item with a check mark; choosing it toggles `is_checked`.
auto menu_item(const char *label, bool &is_checked) -> bool;

// The menu of the last widget, at a right click on it, and the one of the panel's empty space. Call end_context_menu()
// only when they return true.
[[nodiscard]] auto begin_context_menu(const char *id) -> bool;
[[nodiscard]] auto begin_empty_space_menu(const char *id) -> bool;
auto end_context_menu() -> void;
// A button that opens a menu. Call end_context_menu() only when it returns true.
[[nodiscard]] auto begin_menu_button(const char *label, bool is_enabled = true) -> bool;

// "Ctrl+S", "Ctrl+Shift+Z", "Alt+W", "F2" or "Del" was pressed in this frame. Not while a window blocks the others, a
// popup is open or the mouse drags something.
[[nodiscard]] auto is_shortcut_pressed(std::string_view shortcut) -> bool;
// The keyboard types into a text field, and end_typing() commits that: the field reports it in this frame.
[[nodiscard]] auto is_typing() -> bool;
auto end_typing() -> void;

// The system's clipboard, which other programs share. Empty when it has no text.
auto set_clipboard_text(const std::string &text) -> void;
[[nodiscard]] auto clipboard_text() -> std::string;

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
