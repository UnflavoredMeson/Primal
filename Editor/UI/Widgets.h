// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Theme.h"
#include "Utilities/MathTypes.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// The editor's widgets: what panels draw with. Only the UI layer includes ImGui; everything above it calls these.
//
// A label is also the widget's id: "Name##2" shows "Name", "##name" shows nothing. Two widgets in one window need
// different ids. A widget that edits another object in the next frame (the details panel after a new selection) needs
// an id of its own for each object too, or an edit that ends in that frame goes to the wrong one.
namespace primal::editor::ui
{

[[nodiscard]] auto button(const char *label, bool is_enabled = true) -> bool;
// The one button a window is about.
[[nodiscard]] auto primary_button(const char *label, bool is_enabled = true) -> bool;
// A button of a row in which one is selected, as tabs are.
[[nodiscard]] auto choice_button(const char *label, bool is_selected) -> bool;
// A button for an icon (ICON_LC_*) with a tooltip, which also shows while the button is disabled.
[[nodiscard]] auto icon_button(const char *label, const char *tooltip, bool is_enabled = true) -> bool;

// A button that shows whether `value` is on, and toggles it. True when pressed.
auto toggle_button(const char *label, bool &value, const char *tooltip) -> bool;

auto text(Color text_color, std::string_view text) -> void;
auto wrapped_text(Color text_color, std::string_view text) -> void;
// A PNG file's picture as wide as the panel's rest, but not larger than it is. Nothing for a file that can't be read.
auto picture(const std::filesystem::path &png) -> void;
auto separator() -> void;
// Over the rest of the line, or `width` letters of the font's size, with a text on it. No fraction: it is busy, for how
// long isn't known.
auto progress_bar(std::optional<f32> fraction, const std::string &text, f32 width = 0.f) -> void;
// The next widget goes to the right of the last one.
auto same_line() -> void;
// Seconds since the last frame.
[[nodiscard]] auto frame_time() -> f32;

// What an editing widget did this frame. A drag or typing changes the value in many frames and is one undo step:
// `ended` says that it is over.
struct EditResult
{
    bool changed{false};
    bool ended{false};
    u32 axes{0}; // of axis_fields(): a bit for each number that changed
};

// Until end_disabled(): the widgets show their values and can't be changed.
auto begin_disabled(bool is_disabled = true) -> void;
auto end_disabled() -> void;
// Until end_mixed(): the value stands for several that aren't the same, and a dash shows in its place. Entering it
// again as it is changes it too, for all of them. A mixed checkbox turns on.
auto begin_mixed(bool is_mixed = true) -> void;
auto end_mixed() -> void;

[[nodiscard]] auto checkbox(const char *label, bool &value) -> EditResult;
// Numbers to drag, or to type after a double click. min >= max: no limits.
[[nodiscard]] auto drag_number(const char *label, f32 &value, f32 speed, f32 min = 0.f, f32 max = 0.f) -> EditResult;
[[nodiscard]] auto drag_integer(const char *label, s64 &value, s64 min = 0, s64 max = 0) -> EditResult;
// One to four numbers side by side, each marked with its axis color (X red, Y green, Z blue, W gray). `mixed` has a bit
// for each that is mixed, see begin_mixed().
[[nodiscard]] auto axis_fields(const char *label, std::span<f32> values, f32 speed, u32 mixed = 0) -> EditResult;
// Red, green and blue, with a color picker. The values may be above 1.
[[nodiscard]] auto color_field(const char *label, std::span<f32, 3> rgb) -> EditResult;
// A text that changes `value` only when the typing is committed (Enter, or the field losing the focus); Escape reverts.
[[nodiscard]] auto text_field(const char *label, std::string &value) -> EditResult;
// A text field over the rest of a row whose name is being changed. `is_new` in its first frame: it takes the keyboard
// with all of the text selected.
[[nodiscard]] auto rename_field(const char *label, std::string &value, bool is_new) -> EditResult;
// A text that changes `value` with every key; true when it did. `hint` shows while it is empty. `width` in letters of
// the font's size: 0 takes the rest of the line, a negative one leaves that much of it.
auto live_text_field(const char *label, std::string &value, const char *hint, f32 width) -> bool;
// A button that opens a list of whatever is drawn until end_dropdown(), which is called only when it returns true.
// A click on a list_row() closes it.
// `width` in letters of the font's size; 0 in a property grid, where it fills the column. `was_opened` is set in the
// first frame of the list.
[[nodiscard]] auto begin_dropdown(const char *label, const char *title, f32 width, bool *was_opened = nullptr) -> bool;
auto end_dropdown() -> void;
[[nodiscard]] auto combo(const char *label, std::span<const std::string> items, u32 &selected) -> EditResult;

// A row of a list: a title, and optionally a picture before it, a second line and a note at the right.
struct ListRow
{
    std::string id; // different in each row of a list
    std::string title;
    std::string detail;
    std::string note;
    std::filesystem::path picture{}; // a PNG file
    bool is_selected{false};
    bool is_dimmed{false};
    bool has_problem{false}; // `detail` says which
};
struct RowResult
{
    bool is_clicked{false};
    bool is_double_clicked{false};
    bool is_ctrl_down{false};
};
[[nodiscard]] auto list_row(const ListRow &row) -> RowResult;

// A row of a tree. Its children follow it, then end_tree_row(), both only when it is open.
struct TreeRow
{
    std::string id; // different in each row on one level
    std::string label;
    std::string detail; // dimmed, after the label
    bool is_selected{false};
    bool is_dimmed{false};
    bool is_accented{false};
    bool has_children{false};
    bool is_open_by_default{false};
    bool must_open{false}; // in this frame, to show a row in it
};
struct TreeRowResult
{
    bool is_open{false};
    bool is_clicked{false};        // the button went down, not on the arrow
    bool is_released{false};       // it went up again without a drag
    bool is_double_clicked{false}; // without Ctrl and Shift
    bool is_ctrl_down{false};
    bool is_shift_down{false};
};
[[nodiscard]] auto tree_row(const TreeRow &row) -> TreeRowResult;
auto end_tree_row() -> void;

enum class SplitterAxis : u8
{
    columns, // moves left and right
    rows,    // up and down
    both,    // where two of them cross
};
struct SplitterResult
{
    bool is_dragged{false};
    bool is_reset{false}; // double-clicked
    math::v2 position{};  // while dragging: where the mouse has the line's top-left corner on the screen
};
// The line between two areas, `size` pixels at `min` on the screen. It can be grabbed a little beside it too, so it
// comes before what lies next to it, and the crossing before its two lines.
[[nodiscard]] auto splitter(const char *id, math::v2 min, math::v2 size, SplitterAxis axis) -> SplitterResult;

// The last widget can be dragged. `type` says what the payload is, `label` shows at the mouse.
auto drag_source(const char *type, std::string_view payload, std::string_view label) -> void;
// The payload that was dropped on the last widget in this frame.
[[nodiscard]] auto drop_target(const char *type) -> std::optional<std::string>;
// The same for what is left of the panel below the last widget.
[[nodiscard]] auto free_space_drop_target(const char *type) -> std::optional<std::string>;

// A two-column grid, label and editor. Call end_property_grid() only when it returns true. Each row starts with
// property_label(), and the widget after it fills the second column. With `reset`, the label has a button that sets it.
[[nodiscard]] auto begin_property_grid(const char *id) -> bool;
auto property_label(std::string_view label, const char *tooltip = nullptr, bool *reset = nullptr) -> void;
auto end_property_grid() -> void;

// A collapsing section, open by default. With `remove`, a remove button on its header sets it true. Call end_section()
// only when it returns true.
[[nodiscard]] auto begin_section(const char *label, bool *remove = nullptr) -> bool;
auto end_section() -> void;

}
