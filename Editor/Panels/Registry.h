// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The editor's panels and menu items. The editor's own register here the way a game's editor extensions will: the
// editor's UI draws whatever is registered and names no panel itself.
namespace primal::editor::panels
{

using panel_function = void (*)(model::EditorState &);

struct PanelInfo
{
    const char *title; // also its id: unique, and kept in the dock layout
    const char *icon;  // an ICON_LC_* string, or ""
    panel_function draw;
    bool is_open_by_default{true};
    bool is_flush{false}; // no padding, for a panel that is one picture
};

struct MenuItem
{
    const char *path; // "File/Open...": the menu "File", the item "Open..."
    panel_function run;
    const char *shortcut{nullptr};  // "Ctrl+S", see ui::is_shortcut_pressed()
    bool works_while_typing{false}; // the shortcut commits the typed text first; the others wait for the end of it
    auto (*is_enabled)(const model::EditorState &) -> bool{nullptr};   // null: always
    auto (*label)(const model::EditorState &) -> std::string{nullptr}; // null: the item's name
};

// A title registered twice is an error (logged); the first registration stays.
auto register_panel(const PanelInfo &info) -> void;
auto register_menu_item(const MenuItem &item) -> void;

// In registration order.
[[nodiscard]] auto registered_panels() -> std::span<const PanelInfo>;
[[nodiscard]] auto is_panel_open(u32 index) -> bool;
auto set_panel_open(u32 index, bool open) -> void;

// The menus in the order their first item was registered, and a menu's items in registration order.
[[nodiscard]] auto menus() -> std::vector<std::string_view>;
[[nodiscard]] auto menu_items_of(std::string_view menu) -> std::vector<MenuItem>;
// The item whose shortcut was pressed in this frame, if it is enabled.
[[nodiscard]] auto pressed_menu_item(const model::EditorState &state) -> std::optional<MenuItem>;
// The item's name in its menu ("Open..." of "File/Open...").
[[nodiscard]] auto item_name(const MenuItem &item) -> std::string_view;

// The titles of the closed panels, to keep over a restart, and closing those (a title that isn't registered is
// ignored).
[[nodiscard]] auto closed_panels() -> std::vector<std::string>;
auto close_panels(std::span<const std::string> titles) -> void;

// Forgets every panel and menu item, when the editor ends.
auto clear_registry() -> void;

}
