// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Widgets.h"

#include "ImGuiBackend.h"
#include "Theme.h"

#include <IconsLucide.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>

namespace primal::editor::ui
{
namespace
{

// Six digits: about what an f32 holds. ImGui rounds the value to what it shows, so fewer digits would move a large
// value in steps.
constexpr const char *number_format{"%.6g"};
constexpr f32 axis_mark_width{3.f};

// std::string as ImGui's text buffer: it grows as the text does.
auto resize_callback(ImGuiInputTextCallbackData *const data) -> int
{
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize)
    {
        auto *const value{static_cast<std::string *>(data->UserData)};
        value->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = value->data();
    }
    return 0;
}

// ImGui's result for a widget that is held or typed into.
auto edit_result(const bool changed) -> EditResult
{
    return {.changed = changed, .ended = ImGui::IsItemDeactivated()};
}

}

auto button(const char *const label, const bool is_enabled) -> bool
{
    ImGui::BeginDisabled(!is_enabled);
    const bool is_pressed{ImGui::Button(label)};
    ImGui::EndDisabled();
    return is_pressed;
}

auto icon_button(const char *const label, const char *const tooltip, const bool is_enabled) -> bool
{
    const bool is_pressed{button(label, is_enabled)};
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::SetTooltip("%s", tooltip);
    }
    return is_pressed;
}

auto primary_button(const char *const label, const bool is_enabled) -> bool
{
    ImGui::PushStyleColor(ImGuiCol_Button, color(Color::primary_action));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_WindowBg)); // the button is light
    const bool is_pressed{button(label, is_enabled)};
    ImGui::PopStyleColor(2);
    return is_pressed;
}

auto choice_button(const char *const label, const bool is_selected) -> bool
{
    ImGui::PushStyleColor(ImGuiCol_Button, is_selected ? ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive) : ImVec4{});
    const bool is_pressed{button(label)};
    ImGui::PopStyleColor();
    return is_pressed;
}

auto toggle_button(const char *const label, bool &value, const char *const tooltip) -> bool
{
    const bool was_on{value};
    if (!was_on)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, color(Color::disabled));
    }
    const bool is_pressed{icon_button(label, tooltip)};
    if (!was_on)
    {
        ImGui::PopStyleColor();
    }
    value = is_pressed ? !was_on : was_on;
    return is_pressed;
}

auto text(const Color text_color, const std::string_view text) -> void
{
    ImGui::PushStyleColor(ImGuiCol_Text, color(text_color));
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage): the end goes with it
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopStyleColor();
}

auto wrapped_text(const Color text_color, const std::string_view text) -> void
{
    ImGui::PushTextWrapPos(0.f);
    primal::editor::ui::text(text_color, text);
    ImGui::PopTextWrapPos();
}

auto picture(const std::filesystem::path &png) -> void
{
    const imgui_backend::FileImage image{imgui_backend::file_image(png)};
    if (image.width == 0)
    {
        return;
    }
    const f32 width{std::min(ImGui::GetContentRegionAvail().x, static_cast<f32>(image.width))};
    ImGui::Image(
        ImTextureRef{image.id}, {width, width * static_cast<f32>(image.height) / static_cast<f32>(image.width)});
}

auto separator() -> void
{
    ImGui::Separator();
}

auto same_line() -> void
{
    ImGui::SameLine();
}

auto frame_time() -> f32
{
    return ImGui::GetIO().DeltaTime;
}

auto checkbox(const char *const label, bool &value) -> EditResult
{
    const bool changed{ImGui::Checkbox(label, &value)};
    return {.changed = changed, .ended = changed};
}

auto drag_number(const char *const label, f32 &value, const f32 speed, const f32 min, const f32 max) -> EditResult
{
    // AlwaysClamp without limits would clamp to ImGui's 0 to 0.
    const bool has_limits{min < max};
    return edit_result(
        ImGui::DragFloat(
            label,
            &value,
            speed,
            has_limits ? min : 0.f,
            has_limits ? max : 0.f,
            number_format,
            has_limits ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None));
}

auto drag_integer(const char *const label, s64 &value, const s64 min, const s64 max) -> EditResult
{
    const bool has_limits{min < max};
    return edit_result(
        ImGui::DragScalar(
            label,
            ImGuiDataType_S64,
            &value,
            1.f,
            has_limits ? &min : nullptr,
            has_limits ? &max : nullptr,
            nullptr,
            has_limits ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None));
}

auto axis_fields(const char *const label, const std::span<f32> values, const f32 speed) -> EditResult
{
    constexpr std::array axes{Color::axis_x, Color::axis_y, Color::axis_z, Color::axis_w};
    const size_t count{(std::min)(values.size(), axes.size())};
    if (count == 0)
    {
        return {};
    }
    const ImGuiStyle &style{ImGui::GetStyle()};
    const f32 spacing{style.ItemInnerSpacing.x};
    const f32 width{(ImGui::CalcItemWidth() - spacing * static_cast<f32>(count - 1)) / static_cast<f32>(count)};
    EditResult result{};
    ImGui::PushID(label);
    for (size_t i{0}; i < count; ++i)
    {
        if (i > 0)
        {
            ImGui::SameLine(0.f, spacing);
        }
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth((std::max)(width, 1.f));
        const EditResult field{drag_number("##axis", values[i], speed)};
        result.changed |= field.changed;
        result.ended |= field.ended;
        // The axis mark: a bar on the field's left edge.
        const ImVec2 min{ImGui::GetItemRectMin()};
        const ImVec2 max{ImGui::GetItemRectMax()};
        ImGui::GetWindowDrawList()->AddRectFilled(
            min,
            {min.x + axis_mark_width * style.FontScaleDpi, max.y},
            ImGui::GetColorU32(color(axes[i])), // fades with a disabled field
            style.FrameRounding,
            ImDrawFlags_RoundTopLeft | ImDrawFlags_RoundBottomLeft);
        ImGui::PopID();
    }
    ImGui::PopID();
    return result;
}

auto text_field(const char *const label, std::string &value) -> EditResult
{
    // ImGui keeps the text being typed, and gives it to this copy in every frame, also in the one that ends the typing.
    std::string text{value};
    ImGui::InputText(
        label, text.data(), text.capacity() + 1, ImGuiInputTextFlags_CallbackResize, &resize_callback, &text);
    EditResult result{edit_result(false)};
    if (ImGui::IsItemDeactivatedAfterEdit() && text != value)
    {
        value = text;
        result.changed = true;
    }
    return result;
}

auto live_text_field(const char *const label, std::string &value, const char *const hint, const f32 width) -> bool
{
    // ImGui: a negative width leaves that much to the right.
    ImGui::SetNextItemWidth(width == 0.f ? -FLT_MIN : width * ImGui::GetFontSize());
    return ImGui::InputTextWithHint(
        label, hint, value.data(), value.capacity() + 1, ImGuiInputTextFlags_CallbackResize, &resize_callback, &value);
}

auto begin_dropdown(const char *const label, const char *const title, const f32 width) -> bool
{
    ImGui::SetNextItemWidth(width * ImGui::GetFontSize());
    return ImGui::BeginCombo(label, title, ImGuiComboFlags_HeightLarge);
}

auto end_dropdown() -> void
{
    ImGui::EndCombo();
}

auto combo(const char *const label, const std::span<const std::string> items, u32 &selected) -> EditResult
{
    const char *const preview{selected < items.size() ? items[selected].c_str() : ""};
    bool changed{false};
    if (ImGui::BeginCombo(label, preview))
    {
        for (u32 i{0}; i < items.size(); ++i)
        {
            const bool is_selected{i == selected};
            ImGui::PushID(static_cast<int>(i)); // two items may have the same name
            if (ImGui::Selectable(items[i].c_str(), is_selected) && !is_selected)
            {
                selected = i;
                changed = true;
            }
            ImGui::PopID();
            if (is_selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return {.changed = changed, .ended = changed};
}

auto list_row(const ListRow &row) -> RowResult
{
    const ImGuiStyle &style{ImGui::GetStyle()};
    const f32 line{ImGui::GetTextLineHeight()};
    const f32 lines{row.detail.empty() && row.picture.empty() ? 1.f : 2.f};
    const f32 height{line * lines + style.FramePadding.y * 2.f};
    const ImVec2 min{ImGui::GetCursorScreenPos()};
    const f32 right{min.x + ImGui::GetContentRegionAvail().x - style.FramePadding.x};

    ImGui::PushID(row.id.c_str());
    const bool is_clicked{
        ImGui::Selectable("##row", row.is_selected, ImGuiSelectableFlags_AllowDoubleClick, {0.f, height})};
    ImGui::PopID();
    const RowResult result{
        .is_clicked = is_clicked,
        .is_double_clicked = is_clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)};

    ImDrawList &draw_list{*ImGui::GetWindowDrawList()};
    f32 x{min.x + style.FramePadding.x};
    const f32 top{min.y + style.FramePadding.y};
    if (!row.picture.empty())
    {
        const f32 side{line * lines};
        if (const imgui_backend::FileImage image{imgui_backend::file_image(row.picture)}; image.width > 0)
        {
            draw_list.AddImage(ImTextureRef{image.id}, {x, top}, {x + side, top + side});
        }
        x += side + style.ItemSpacing.x;
    }
    // One line of text, or centered beside the picture.
    const f32 title_y{row.detail.empty() ? top + line * (lines - 1.f) * 0.5f : top};
    const u32 title_color{color(row.is_dimmed ? Color::disabled : Color::text)};
    const f32 note_x{right - ImGui::CalcTextSize(row.note.c_str()).x};
    draw_list.AddText({note_x, title_y}, color(Color::disabled), row.note.c_str());
    // Long texts end before the note and the edge.
    draw_list.PushClipRect(min, {note_x - style.ItemSpacing.x, min.y + height}, true);
    draw_list.AddText({x, title_y}, title_color, row.title.c_str());
    draw_list.PopClipRect();
    draw_list.PushClipRect(min, {right, min.y + height}, true);
    draw_list.AddText({x, top + line}, color(Color::disabled), row.detail.c_str());
    draw_list.PopClipRect();
    return result;
}

auto begin_property_grid(const char *const id) -> bool
{
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX))
    {
        return false;
    }
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    return true;
}

auto property_label(const std::string_view label, const char *const tooltip) -> void
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage): the end goes with it
    ImGui::TextUnformatted(label.data(), label.data() + label.size());
    if (tooltip != nullptr)
    {
        ImGui::SetItemTooltip("%s", tooltip);
    }
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN); // the whole column
}

auto end_property_grid() -> void
{
    ImGui::EndTable();
}

auto begin_section(const char *const label, bool *const remove) -> bool
{
    ImGui::PushID(label);
    const f32 right{ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x};
    ImGui::PushFont(fonts().heading, 0.f);
    const bool is_open{ImGui::CollapsingHeader(
        label, ImGuiTreeNodeFlags_DefaultOpen | (remove ? ImGuiTreeNodeFlags_AllowOverlap : ImGuiTreeNodeFlags_None))};
    ImGui::PopFont();
    if (remove != nullptr)
    {
        const f32 size{ImGui::GetFrameHeight()};
        ImGui::SameLine(right - size);
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32_BLACK_TRANS);
        if (ImGui::Button(ICON_LC_X "##remove", {size, size}))
        {
            *remove = true;
        }
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Remove");
    }
    if (!is_open)
    {
        ImGui::PopID();
    }
    return is_open;
}

auto end_section() -> void
{
    ImGui::PopID();
}

}
