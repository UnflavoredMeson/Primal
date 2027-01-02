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
#include <utility>

namespace primal::editor::ui
{
namespace
{

// Six digits: about what an f32 holds. ImGui rounds the value to what it shows, so fewer digits would move a large
// value in steps.
constexpr const char *number_format{"%.6g"};
constexpr f32 axis_mark_width{3.f};
constexpr f32 splitter_grab{3.f}; // pixels beside the line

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

// Whether the next widget is between begin_mixed() and end_mixed().
auto is_mixed() -> bool
{
    return (ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_MixedValue) != 0;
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

auto progress_bar(const std::optional<f32> fraction, const std::string &text, const f32 width) -> void
{
    // ImGui moves the bar back and forth for a negative one.
    const f32 value{fraction ? *fraction : -static_cast<f32>(ImGui::GetTime())};
    ImGui::ProgressBar(value, {width > 0.f ? width * ImGui::GetFontSize() : -FLT_MIN, 0.f}, text.c_str());
}

auto same_line() -> void
{
    ImGui::SameLine();
}

auto frame_time() -> f32
{
    return ImGui::GetIO().DeltaTime;
}

auto begin_disabled(const bool is_disabled) -> void
{
    ImGui::BeginDisabled(is_disabled);
}

auto end_disabled() -> void
{
    ImGui::EndDisabled();
}

auto begin_mixed(const bool is_mixed) -> void
{
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, is_mixed);
}

auto end_mixed() -> void
{
    ImGui::PopItemFlag();
}

auto checkbox(const char *const label, bool &value) -> EditResult
{
    bool is_on{value && !is_mixed()}; // a click on a mixed one turns it on
    const bool changed{ImGui::Checkbox(label, &is_on)};
    value = changed ? is_on : value;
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

auto axis_fields(const char *const label, const std::span<f32> values, const f32 speed, const u32 mixed) -> EditResult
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
        const u32 bit{1u << i};
        begin_mixed((mixed & bit) != 0);
        const EditResult field{drag_number("##axis", values[i], speed)};
        end_mixed();
        result.changed |= field.changed;
        result.axes |= field.changed ? bit : 0;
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

auto color_field(const char *const label, const std::span<f32, 3> rgb) -> EditResult
{
    return edit_result(ImGui::ColorEdit3(label, rgb.data(), ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR));
}

namespace
{

auto edit_text(const char *const label, std::string &value, const ImGuiInputTextFlags flags) -> EditResult
{
    // ImGui keeps the text being typed, and gives it to this copy in every frame, also in the one that ends the typing.
    std::string text{value};
    ImGui::InputText(
        label, text.data(), text.capacity() + 1, flags | ImGuiInputTextFlags_CallbackResize, &resize_callback, &text);
    EditResult result{edit_result(false)};
    const ImGuiInputTextState *const state{ImGui::GetInputTextState(ImGui::GetItemID())};
    const bool is_entered{state != nullptr && state->ValidatedThisFrame};
    if (ImGui::IsItemDeactivatedAfterEdit() && (text != value || (is_mixed() && is_entered)))
    {
        value = text;
        result.changed = true;
    }
    return result;
}

}

auto text_field(const char *const label, std::string &value) -> EditResult
{
    return edit_text(label, value, ImGuiInputTextFlags_None);
}

auto rename_field(const char *const label, std::string &value, const bool is_new) -> EditResult
{
    if (is_new)
    {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    return edit_text(label, value, ImGuiInputTextFlags_AutoSelectAll);
}

auto live_text_field(const char *const label, std::string &value, const char *const hint, const f32 width) -> bool
{
    // ImGui: a negative width leaves that much to the right.
    ImGui::SetNextItemWidth(width == 0.f ? -FLT_MIN : width * ImGui::GetFontSize());
    return ImGui::InputTextWithHint(
        label, hint, value.data(), value.capacity() + 1, ImGuiInputTextFlags_CallbackResize, &resize_callback, &value);
}

namespace
{

// ImGui doesn't tell the test engine a combo's label, and tests look for it.
auto tell_combo_label(
    [[maybe_unused]] const ImGuiID id,
    [[maybe_unused]] const char *const label,
    [[maybe_unused]] const bool is_open) -> void
{
    // NOLINTNEXTLINE(misc-const-correctness): the test engine's hook takes the context as non-const
    [[maybe_unused]] ImGuiContext &g{*ImGui::GetCurrentContext()};
    IMGUI_TEST_ENGINE_ITEM_INFO(id, label, ImGuiItemStatusFlags_Openable | (is_open ? ImGuiItemStatusFlags_Opened : 0));
}

}

auto begin_dropdown(const char *const label, const char *const title, const f32 width, bool *const was_opened) -> bool
{
    if (width != 0.f)
    {
        ImGui::SetNextItemWidth(width * ImGui::GetFontSize());
    }
    const ImGuiID id{ImGui::GetID(label)};
    const bool is_open{ImGui::BeginCombo(label, is_mixed() ? "-" : title, ImGuiComboFlags_HeightLarge)};
    tell_combo_label(id, label, is_open);
    if (is_open && was_opened != nullptr && ImGui::IsWindowAppearing())
    {
        *was_opened = true;
    }
    return is_open;
}

auto end_dropdown() -> void
{
    ImGui::EndCombo();
}

auto combo(const char *const label, const std::span<const std::string> items, u32 &selected) -> EditResult
{
    const bool has_value{selected < items.size() && !is_mixed()};
    const char *const preview{has_value ? items[selected].c_str() : is_mixed() ? "-" : ""};
    bool changed{false};
    const ImGuiID id{ImGui::GetID(label)};
    const bool is_open{ImGui::BeginCombo(label, preview)};
    tell_combo_label(id, label, is_open);
    if (is_open)
    {
        for (u32 i{0}; i < items.size(); ++i)
        {
            const bool is_selected{has_value && i == selected};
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
        .is_double_clicked = is_clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left),
        .is_ctrl_down = ImGui::GetIO().KeyCtrl};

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
    draw_list.AddText({x, top + line}, color(row.has_problem ? Color::warning : Color::disabled), row.detail.c_str());
    draw_list.PopClipRect();
    return result;
}

auto tree_row(const TreeRow &row) -> TreeRowResult
{
    ImGuiTreeNodeFlags flags{ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow};
    flags |= row.is_selected ? ImGuiTreeNodeFlags_Selected : ImGuiTreeNodeFlags_None;
    flags |= row.has_children ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_Leaf;
    flags |= row.is_open_by_default ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
    if (row.must_open)
    {
        ImGui::SetNextItemOpen(true);
    }
    const Color text_color{row.is_dimmed ? Color::disabled : row.is_accented ? Color::accent : Color::text};
    ImGui::PushStyleColor(ImGuiCol_Text, color(text_color));
    const bool is_open{ImGui::TreeNodeEx((row.label + "###" + row.id).c_str(), flags)};
    ImGui::PopStyleColor();
    const bool is_on_label{ImGui::IsItemHovered() && !ImGui::IsItemToggledOpen()};
    const ImGuiIO &io{ImGui::GetIO()};
    const TreeRowResult result{
        .is_open = is_open,
        .is_clicked = ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen(),
        .is_released = is_on_label && ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                       !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left),
        .is_double_clicked =
            is_on_label && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !io.KeyCtrl && !io.KeyShift,
        .is_ctrl_down = io.KeyCtrl,
        .is_shift_down = io.KeyShift};
    if (!row.detail.empty())
    {
        // Drawn, not an item: menus and drags belong to the row.
        const ImVec2 min{ImGui::GetItemRectMin()};
        const ImVec2 max{ImGui::GetItemRectMax()};
        const f32 x{
            min.x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::CalcTextSize(row.label.c_str()).x +
            ImGui::GetStyle().ItemSpacing.x};
        ImDrawList &draw_list{*ImGui::GetWindowDrawList()};
        draw_list.PushClipRect(min, max, true);
        const f32 y{(min.y + max.y - ImGui::GetTextLineHeight()) * 0.5f};
        draw_list.AddText({x, y}, color(Color::disabled), row.detail.c_str());
        draw_list.PopClipRect();
    }
    return result;
}

auto end_tree_row() -> void
{
    ImGui::TreePop();
}

auto drag_source(const char *const type, const std::string_view payload, const std::string_view label) -> void
{
    if (ImGui::BeginDragDropSource())
    {
        ImGui::SetDragDropPayload(type, payload.data(), payload.size());
        text(Color::text, label);
        ImGui::EndDragDropSource();
    }
}

auto drop_target(const char *const type) -> std::optional<std::string>
{
    std::optional<std::string> dropped;
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload *const payload{ImGui::AcceptDragDropPayload(type)})
        {
            dropped.emplace(static_cast<const char *>(payload->Data), static_cast<size_t>(payload->DataSize));
        }
        ImGui::EndDragDropTarget();
    }
    return dropped;
}

auto free_space_drop_target(const char *const type) -> std::optional<std::string>
{
    const ImVec2 size{ImGui::GetContentRegionAvail()};
    if (size.x < 1.f || size.y < 1.f)
    {
        return std::nullopt;
    }
    ImGui::Dummy(size);
    return drop_target(type);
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

auto property_label(const std::string_view label, const char *const tooltip, bool *const reset) -> void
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
    if (reset != nullptr)
    {
        ImGui::PushID(label.data(), label.data() + label.size());
        const f32 size{ImGui::GetFrameHeight()};
        ImGui::SameLine();
        // At the column's right edge.
        const f32 rest{ImGui::GetContentRegionAvail().x - size};
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + rest);
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32_BLACK_TRANS);
        *reset = ImGui::Button(ICON_LC_UNDO_2 "##reset", {size, size});
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Back to the default");
        ImGui::PopID();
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

auto splitter(const char *const id, const math::v2 min, const math::v2 size, const SplitterAxis axis) -> SplitterResult
{
    const math::v2 grab{
        .x = axis != SplitterAxis::rows ? splitter_grab : 0.f,
        .y = axis != SplitterAxis::columns ? splitter_grab : 0.f};
    ImGui::SetCursorScreenPos({min.x - grab.x, min.y - grab.y});
    ImGui::InvisibleButton(id, {size.x + 2.f * grab.x, size.y + 2.f * grab.y});
    const bool is_held{ImGui::IsItemActive()};
    const bool is_lit{is_held || ImGui::IsItemHovered()};
    if (is_lit)
    {
        constexpr std::array cursors{ImGuiMouseCursor_ResizeEW, ImGuiMouseCursor_ResizeNS, ImGuiMouseCursor_ResizeAll};
        ImGui::SetMouseCursor(cursors.at(std::to_underlying(axis)));
    }
    if (axis != SplitterAxis::both)
    {
        ImGui::GetWindowDrawList()->AddRectFilled(
            {min.x, min.y},
            {min.x + size.x, min.y + size.y},
            is_lit ? color(Color::accent) : ImGui::GetColorU32(ImGuiCol_Border));
    }
    // By the place where it was grabbed, not by the mouse's steps: past a limit those would add up to a wrong place.
    // The press that ends a double click moves nothing, or it would undo the reset.
    const ImGuiContext &g{*ImGui::GetCurrentContext()};
    const bool is_double{g.IO.MouseClickedLastCount[ImGuiMouseButton_Left] > 1};
    return {
        .is_dragged = is_held && !is_double,
        .is_reset = is_held && is_double && ImGui::IsItemActivated(),
        .position = {
            .x = g.IO.MousePos.x - g.ActiveIdClickOffset.x + grab.x,
            .y = g.IO.MousePos.y - g.ActiveIdClickOffset.y + grab.y}};
}

auto end_section() -> void
{
    ImGui::PopID();
}

}
