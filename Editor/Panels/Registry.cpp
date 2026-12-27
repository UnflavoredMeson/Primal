// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Registry.h"

#include "Core/Log.h"
#include "Layout.h"

#include <algorithm>

namespace primal::editor::panels
{
namespace
{

struct Registry
{
    std::vector<PanelInfo> panels;
    std::vector<bool> open;
    std::vector<MenuItem> items;
};

auto registry() -> Registry &
{
    static Registry r{};
    return r;
}

auto menu_of(const MenuItem &item) -> std::string_view
{
    const std::string_view path{item.path};
    return path.substr(0, path.find('/'));
}

}

auto register_panel(const PanelInfo &info) -> void
{
    Registry &r{registry()};
    const std::string_view title{info.title};
    if (std::ranges::any_of(r.panels, [&](const PanelInfo &p) { return std::string_view{p.title} == title; }))
    {
        log::error(
            log::Category::editor, "A panel named '{}' is registered already; the second one is left out.", title);
        return;
    }
    r.panels.push_back(info);
    r.open.push_back(info.is_open_by_default);
}

auto register_menu_item(const MenuItem &item) -> void
{
    if (std::string_view{item.path}.find('/') == std::string_view::npos)
    {
        log::error(log::Category::editor, "The menu item '{}' names no menu (\"Menu/Item\").", item.path);
        return;
    }
    registry().items.push_back(item);
}

auto registered_panels() -> std::span<const PanelInfo>
{
    return registry().panels;
}

auto is_panel_open(const u32 index) -> bool
{
    const Registry &r{registry()};
    return index < r.open.size() && r.open[index];
}

auto set_panel_open(const u32 index, const bool open) -> void
{
    if (Registry &r{registry()}; index < r.open.size())
    {
        r.open[index] = open;
    }
}

auto menus() -> std::vector<std::string_view>
{
    std::vector<std::string_view> result;
    for (const MenuItem &item : registry().items)
    {
        if (const std::string_view menu{menu_of(item)}; std::ranges::find(result, menu) == result.end())
        {
            result.push_back(menu);
        }
    }
    return result;
}

auto menu_items_of(const std::string_view menu) -> std::vector<MenuItem>
{
    std::vector<MenuItem> result;
    std::ranges::copy_if(
        registry().items, std::back_inserter(result), [&](const MenuItem &i) { return menu_of(i) == menu; });
    return result;
}

auto pressed_menu_item(const model::EditorState &state) -> std::optional<MenuItem>
{
    for (const MenuItem &item : registry().items)
    {
        if (item.shortcut != nullptr && (item.works_while_typing || !ui::is_typing()) &&
            ui::is_shortcut_pressed(item.shortcut) && (item.is_enabled == nullptr || item.is_enabled(state)))
        {
            return item;
        }
    }
    return std::nullopt;
}

auto item_name(const MenuItem &item) -> std::string_view
{
    const std::string_view path{item.path};
    return path.substr(path.find('/') + 1);
}

auto closed_panels() -> std::vector<std::string>
{
    std::vector<std::string> titles;
    for (u32 i{0}; i < registry().panels.size(); ++i)
    {
        if (!is_panel_open(i))
        {
            titles.emplace_back(registry().panels[i].title);
        }
    }
    return titles;
}

auto close_panels(const std::span<const std::string> titles) -> void
{
    for (u32 i{0}; i < registry().panels.size(); ++i)
    {
        if (std::ranges::contains(titles, std::string_view{registry().panels[i].title}))
        {
            set_panel_open(i, false);
        }
    }
}

auto clear_registry() -> void
{
    registry() = {};
}

}
