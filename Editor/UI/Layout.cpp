// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Layout.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <format>
#include <string>

namespace primal::editor::ui
{
namespace
{

auto in_pixels(const math::v2 letters) -> ImVec2
{
    return {letters.x * ImGui::GetFontSize(), letters.y * ImGui::GetFontSize()};
}

// "Label###id": ImGui's id is only what follows ###, so the label can change.
auto window_name(const std::string_view label, const std::string_view id) -> std::string
{
    std::string name{label};
    name += "###";
    name += id;
    return name;
}

}

auto set_layout_file(const std::filesystem::path &file) -> void
{
    // ImGui keeps the pointer, also while the context is destroyed: the text lives as long as the program.
    static std::string text{};
    const std::u8string utf8{file.u8string()};
    text.assign(utf8.begin(), utf8.end());
    ImGui::GetIO().IniFilename = text.empty() ? nullptr : text.c_str();
}

auto dock_space() -> u32
{
    return ImGui::DockSpaceOverViewport();
}

auto dock_default_layout(const u32 dock_space_id, const DefaultLayout &layout) -> void
{
    constexpr f32 right_share{0.24f};
    constexpr f32 bottom_share{0.28f};
    constexpr f32 details_share{0.6f};
    ImGui::DockBuilderRemoveNodeDockedWindows(dock_space_id);
    ImGui::DockBuilderRemoveNodeChildNodes(dock_space_id);
    if (ImGuiDockNode *const root{ImGui::DockBuilderGetNode(dock_space_id)})
    {
        // When undocking merges the last splits, ImGui leaves the root's pointer to a central node it has deleted,
        // until the next frame. The split below would follow it.
        root->CentralNode = root;
        root->SetLocalFlags(root->LocalFlags | ImGuiDockNodeFlags_CentralNode);
    }
    ImGuiID left{0};
    ImGuiID right_top{0};
    ImGuiID center{0};
    const ImGuiID right{ImGui::DockBuilderSplitNode(dock_space_id, ImGuiDir_Right, right_share, nullptr, &left)};
    const ImGuiID right_bottom{ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, details_share, nullptr, &right_top)};
    const ImGuiID bottom{ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, bottom_share, nullptr, &center)};
    ImGui::DockBuilderDockWindow(window_name({}, layout.center).c_str(), center);
    ImGui::DockBuilderDockWindow(window_name({}, layout.bottom).c_str(), bottom);
    ImGui::DockBuilderDockWindow(window_name({}, layout.bottom_behind).c_str(), bottom);
    // How ImGui makes the id of a window's tab.
    ImGui::DockBuilderGetNode(bottom)->SelectedTabId =
        ImHashStr("#TAB", 0, ImHashStr(window_name({}, layout.bottom).c_str()));
    ImGui::DockBuilderDockWindow(window_name({}, layout.right_top).c_str(), right_top);
    ImGui::DockBuilderDockWindow(window_name({}, layout.right_bottom).c_str(), right_bottom);
    ImGui::DockBuilderFinish(dock_space_id);
}

auto has_place(const std::string_view panel_id) -> bool
{
    const ImGuiID id{ImHashStr(window_name({}, panel_id).c_str())};
    return ImGui::FindWindowByID(id) != nullptr || ImGui::FindWindowSettingsByID(id) != nullptr;
}

auto begin_panel(const std::string_view label, const std::string_view id, bool &is_open, const bool is_flush) -> bool
{
    if (is_flush)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.f, 0.f});
    }
    const bool is_shown{ImGui::Begin(window_name(label, id).c_str(), &is_open, ImGuiWindowFlags_NoCollapse)};
    if (is_flush)
    {
        ImGui::PopStyleVar();
    }
    return is_shown;
}

auto end_panel() -> void
{
    ImGui::End();
}

auto begin_menu_bar() -> bool
{
    return ImGui::BeginMainMenuBar();
}

auto end_menu_bar() -> void
{
    ImGui::EndMainMenuBar();
}

auto begin_menu(const char *const label) -> bool
{
    return ImGui::BeginMenu(label);
}

auto end_menu() -> void
{
    ImGui::EndMenu();
}

auto menu_item(const char *const label, const char *const shortcut, const bool is_enabled) -> bool
{
    return ImGui::MenuItem(label, shortcut, false, is_enabled);
}

auto menu_item(const char *const label, bool &is_checked) -> bool
{
    return ImGui::MenuItem(label, nullptr, &is_checked);
}

auto begin_context_menu(const char *const id) -> bool
{
    // Rows next to each other give the same id: with the item's own, each has a menu of its own.
    return ImGui::BeginPopupContextItem(std::format("{} {}", id, ImGui::GetItemID()).c_str());
}

auto begin_empty_space_menu(const char *const id) -> bool
{
    return ImGui::BeginPopupContextWindow(id, ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems);
}

auto end_context_menu() -> void
{
    ImGui::EndPopup();
}

auto begin_menu_button(const char *const label, const bool is_enabled) -> bool
{
    ImGui::BeginDisabled(!is_enabled);
    if (ImGui::Button(label))
    {
        ImGui::OpenPopup(label);
    }
    ImGui::EndDisabled();
    return ImGui::BeginPopup(label);
}

auto is_shortcut_pressed(std::string_view shortcut) -> bool
{
    ImGuiKeyChord chord{0};
    const auto take{[&](const std::string_view prefix, const ImGuiKeyChord modifier)
                    {
                        if (shortcut.starts_with(prefix))
                        {
                            shortcut.remove_prefix(prefix.size());
                            chord |= modifier;
                        }
                    }};
    take("Ctrl+", ImGuiMod_Ctrl);
    take("Shift+", ImGuiMod_Shift);
    take("Alt+", ImGuiMod_Alt);
    ImGuiKey key{ImGuiKey_None};
    if (shortcut == "Del")
    {
        key = ImGuiKey_Delete;
    }
    else if (shortcut == "F2")
    {
        key = ImGuiKey_F2;
    }
    else if (shortcut.size() == 1 && shortcut.front() >= 'A' && shortcut.front() <= 'Z')
    {
        key = static_cast<ImGuiKey>(ImGuiKey_A + (shortcut.front() - 'A'));
    }
    const bool is_mouse_busy{ImGui::IsAnyItemActive() && !is_typing()};
    return key != ImGuiKey_None && !is_mouse_busy &&
           !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
           ImGui::IsKeyChordPressed(chord | key);
}

auto is_typing() -> bool
{
    return ImGui::GetIO().WantTextInput;
}

auto end_typing() -> void
{
    ImGui::ClearActiveID();
}

auto set_clipboard_text(const std::string &text) -> void
{
    ImGui::SetClipboardText(text.c_str());
}

auto clipboard_text() -> std::string
{
    const char *const text{ImGui::GetClipboardText()};
    return text != nullptr ? text : "";
}

auto begin_modal(const char *const title, const math::v2 size, bool *const is_open) -> bool
{
    if (!ImGui::IsPopupOpen(title))
    {
        ImGui::OpenPopup(title);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize(in_pixels(size));
    const ImGuiWindowFlags fit{size.x > 0.f ? ImGuiWindowFlags_NoResize : ImGuiWindowFlags_AlwaysAutoResize};
    return ImGui::BeginPopupModal(title, is_open, fit | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
}

auto end_modal(const bool is_done) -> void
{
    if (is_done)
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

auto begin_region(const char *const id, const math::v2 size) -> bool
{
    return ImGui::BeginChild(id, in_pixels(size));
}

auto end_region() -> void
{
    ImGui::EndChild();
}

auto clipped_rows(const u32 count, const std::function<void(u32)> &row) -> void
{
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(count));
    while (clipper.Step())
    {
        for (int i{clipper.DisplayStart}; i < clipper.DisplayEnd; ++i)
        {
            row(static_cast<u32>(i));
        }
    }
}

auto scroll_to_end() -> void
{
    ImGui::SetScrollHereY(1.f);
}

auto is_scrolled_to_end() -> bool
{
    return ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.f;
}

}
