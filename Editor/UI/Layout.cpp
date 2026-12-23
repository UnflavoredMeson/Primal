// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Layout.h"

#include <imgui.h>
#include <imgui_internal.h>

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

auto dock_default_layout(const u32 dock_space_id, const std::string_view center, const std::string_view bottom) -> void
{
    constexpr f32 bottom_share{0.28f};
    ImGui::DockBuilderRemoveNodeDockedWindows(dock_space_id);
    ImGui::DockBuilderRemoveNodeChildNodes(dock_space_id);
    ImGuiID center_id{0};
    const ImGuiID bottom_id{
        ImGui::DockBuilderSplitNode(dock_space_id, ImGuiDir_Down, bottom_share, nullptr, &center_id)};
    ImGui::DockBuilderDockWindow(window_name({}, center).c_str(), center_id);
    ImGui::DockBuilderDockWindow(window_name({}, bottom).c_str(), bottom_id);
    ImGui::DockBuilderFinish(dock_space_id);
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

auto menu_item(const char *const label) -> bool
{
    return ImGui::MenuItem(label);
}

auto menu_item(const char *const label, bool &is_checked) -> bool
{
    return ImGui::MenuItem(label, nullptr, &is_checked);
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
