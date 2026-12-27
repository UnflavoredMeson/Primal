// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Canvas.h"

#include "ImGuiBackend.h"
#include "Theme.h"

#include <imgui.h>

namespace primal::editor::ui
{
namespace
{

auto axis(const ImGuiKey plus, const ImGuiKey minus) -> f32
{
    return (ImGui::IsKeyDown(plus) ? 1.f : 0.f) - (ImGui::IsKeyDown(minus) ? 1.f : 0.f);
}

}

auto content_size() -> math::v2
{
    const ImVec2 size{ImGui::GetContentRegionAvail()};
    return {.x = size.x, .y = size.y};
}

auto content_origin() -> math::v2
{
    const ImVec2 origin{ImGui::GetCursorScreenPos()};
    return {.x = origin.x, .y = origin.y};
}

auto set_content_origin(const math::v2 origin) -> void
{
    ImGui::SetCursorScreenPos({origin.x, origin.y});
}

auto begin_overlay(const char *const id, const math::v2 origin, const math::v2 size, const math::v2 offset) -> void
{
    ImGui::PushID(id);
    ImGui::PushClipRect({origin.x, origin.y}, {origin.x + size.x, origin.y + size.y}, true);
    ImGui::SetCursorScreenPos({origin.x + offset.x, origin.y + offset.y});
    ImGui::BeginGroup();
}

auto end_overlay() -> math::v2
{
    ImGui::EndGroup();
    const ImVec2 size{ImGui::GetItemRectSize()};
    ImGui::PopClipRect();
    ImGui::PopID();
    return {.x = size.x, .y = size.y};
}

auto canvas(
    const char *const id,
    const graphics::Surface surface,
    const math::v2 size,
    const std::span<const CanvasLine> lines) -> CanvasInput
{
    if (size.x < 1.f || size.y < 1.f)
    {
        return {};
    }
    const ImVec2 min{ImGui::GetCursorScreenPos()};
    const ImVec2 max{min.x + size.x, min.y + size.y};
    // An item that takes the mouse: a drag on the bare picture would move the panel.
    ImGui::SetNextItemAllowOverlap();
    const bool is_released{ImGui::InvisibleButton(
        id,
        {size.x, size.y},
        ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle)};
    CanvasInput input{.is_hovered = ImGui::IsItemHovered(), .is_dragging = ImGui::IsItemActive()};

    ImDrawList &draw_list{*ImGui::GetWindowDrawList()};
    if (surface.is_valid())
    {
        draw_list.AddImage(ImTextureRef{imgui_backend::surface_image(surface)}, min, max);
    }
    draw_list.PushClipRect(min, max, true);
    for (const CanvasLine &line : lines)
    {
        draw_list.AddLine(
            {min.x + line.a.x, min.y + line.a.y}, {min.x + line.b.x, min.y + line.b.y}, line.color, line.thickness);
    }
    draw_list.PopClipRect();

    const ImGuiIO &io{ImGui::GetIO()};
    input.mouse = {
        .x = (io.MousePos.x - min.x) / size.x * 2.f - 1.f, .y = 1.f - (io.MousePos.y - min.y) / size.y * 2.f};
    input.shift = io.KeyShift;
    input.alt = io.KeyAlt;
    input.ctrl = io.KeyCtrl;
    if (input.is_hovered || input.is_dragging)
    {
        input.wheel = io.MouseWheel;
    }
    if (is_released && !io.KeyAlt && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
    {
        const f32 threshold{io.MouseDragThreshold};
        input.is_clicked = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < threshold * threshold;
        const ImVec2 &pressed{io.MouseClickedPos[ImGuiMouseButton_Left]};
        input.click = {.x = pressed.x - min.x, .y = pressed.y - min.y};
    }
    input.is_second_press = (is_released || input.is_dragging) && io.MouseClickedLastCount[ImGuiMouseButton_Left] > 1;
    if (input.is_dragging)
    {
        input.left = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        input.right = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        input.middle = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        input.mouse_delta = {.x = io.MouseDelta.x, .y = io.MouseDelta.y};
        input.move = {
            .x = axis(ImGuiKey_D, ImGuiKey_A), .y = axis(ImGuiKey_E, ImGuiKey_Q), .z = axis(ImGuiKey_W, ImGuiKey_S)};
    }
    return input;
}

auto outline(const math::v2 origin, const math::v2 size, const u32 color) -> void
{
    ImGui::GetWindowDrawList()->AddRect({origin.x, origin.y}, {origin.x + size.x, origin.y + size.y}, color);
}

auto text_plate_size(const std::string_view text) -> math::v2
{
    const ImVec2 size{ImGui::CalcTextSize(text.data(), text.data() + text.size())};
    const ImVec2 padding{ImGui::GetStyle().FramePadding};
    return {.x = size.x + 2.f * padding.x, .y = size.y + 2.f * padding.y};
}

auto text_plate(const math::v2 origin, const std::string_view text) -> void
{
    ImDrawList &draw_list{*ImGui::GetWindowDrawList()};
    const ImGuiStyle &style{ImGui::GetStyle()};
    const math::v2 size{text_plate_size(text)};
    draw_list.AddRectFilled(
        {origin.x, origin.y},
        {origin.x + size.x, origin.y + size.y},
        ImGui::GetColorU32(ImGuiCol_PopupBg),
        style.FrameRounding);
    draw_list.AddText(
        {origin.x + style.FramePadding.x, origin.y + style.FramePadding.y},
        color(Color::text),
        text.data(),
        text.data() + text.size());
}

}
