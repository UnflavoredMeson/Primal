// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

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
// A button for an icon (ICON_LC_*) with a tooltip, which also shows while the button is disabled.
[[nodiscard]] auto icon_button(const char *label, const char *tooltip, bool is_enabled = true) -> bool;

// What an editing widget did this frame. A drag or typing changes the value in many frames and is one undo step:
// `ended` says that it is over.
struct EditResult
{
    bool changed{false};
    bool ended{false};
};

[[nodiscard]] auto checkbox(const char *label, bool &value) -> EditResult;
// Numbers to drag, or to type after a double click. min >= max: no limits.
[[nodiscard]] auto drag_number(const char *label, f32 &value, f32 speed, f32 min = 0.f, f32 max = 0.f) -> EditResult;
[[nodiscard]] auto drag_integer(const char *label, s64 &value, s64 min = 0, s64 max = 0) -> EditResult;
// One to four numbers side by side, each marked with its axis color (X red, Y green, Z blue, W gray).
[[nodiscard]] auto axis_fields(const char *label, std::span<f32> values, f32 speed) -> EditResult;
// A text that changes `value` only when the typing is committed (Enter, or the field losing the focus); Escape reverts.
[[nodiscard]] auto text_field(const char *label, std::string &value) -> EditResult;
[[nodiscard]] auto combo(const char *label, std::span<const std::string> items, u32 &selected) -> EditResult;

// A two-column grid, label and editor. Call end_property_grid() only when it returns true. Each row starts with
// property_label(), and the widget after it fills the second column.
[[nodiscard]] auto begin_property_grid(const char *id) -> bool;
auto property_label(std::string_view label, const char *tooltip = nullptr) -> void;
auto end_property_grid() -> void;

// A collapsing section, open by default. With `remove`, a remove button on its header sets it true. Call end_section()
// only when it returns true.
[[nodiscard]] auto begin_section(const char *label, bool *remove = nullptr) -> bool;
auto end_section() -> void;

}
