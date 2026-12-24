// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "FieldEditor.h"

#include "Layout.h"
#include "Model/ClassFields.h"
#include "Model/Guid.h"
#include "Model/JsonFile.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace primal::editor::panels
{
namespace
{

using model::json_value;
using reflect::FieldInfo;
using reflect::FieldType;

auto operator|=(ui::EditResult &result, const ui::EditResult other) -> ui::EditResult &
{
    result.changed = result.changed || other.changed;
    result.ended = result.ended || other.ended;
    return result;
}

auto text_of(const json_value &value) -> std::string
{
    return value.is_string() ? value.get<std::string>() : std::string{};
}

// The field's own limits within those of its type. No limits: {0, 0}.
template <class T>
auto integer_limits(const FieldInfo &field) -> std::pair<s64, s64>
{
    constexpr s64 lowest{std::numeric_limits<T>::lowest()};
    constexpr s64 highest{std::numeric_limits<T>::max()};
    constexpr reflect::FieldMeta none{};
    return {
        field.meta.min == none.min ? lowest : std::max(static_cast<s64>(field.meta.min), lowest),
        field.meta.max == none.max ? highest : std::min(static_cast<s64>(field.meta.max), highest)};
}

template <class T>
auto edit_integer(const FieldInfo &field, const char *const id, json_value &value) -> ui::EditResult
{
    s64 number{value.is_number_integer() ? value.get<s64>() : 0};
    const auto [min, max]{integer_limits<T>(field)};
    const ui::EditResult result{ui::drag_integer(id, number, min, max)};
    if (result.changed)
    {
        value = number;
    }
    return result;
}

// 64 bits are text in JSON, and stay whole: they never pass through a floating-point number.
auto edit_s64(const char *const id, json_value &value) -> ui::EditResult
{
    const std::string text{text_of(value)};
    s64 number{0};
    std::from_chars(text.data(), text.data() + text.size(), number);
    const ui::EditResult result{ui::drag_integer(id, number)};
    if (result.changed)
    {
        value = std::to_string(number);
    }
    return result;
}

auto edit_text(const char *const id, json_value &value) -> ui::EditResult
{
    std::string text{text_of(value)};
    const ui::EditResult result{ui::text_field(id, text)};
    if (result.changed)
    {
        value = text;
    }
    return result;
}

auto edit_f32(const FieldInfo &field, const char *const id, json_value &value) -> ui::EditResult
{
    constexpr reflect::FieldMeta none{};
    const bool has_min{field.meta.min != none.min};
    const bool has_max{field.meta.max != none.max};
    f32 number{model::to_f32(value).value_or(0.f)};
    // A drag of 500 pixels goes through a limited range.
    const f32 speed{has_min && has_max ? (field.meta.max - field.meta.min) / 500.f : 0.02f};
    const ui::EditResult result{ui::drag_number(
        id, number, speed, has_min || has_max ? field.meta.min : 0.f, has_min || has_max ? field.meta.max : 0.f)};
    if (result.changed)
    {
        value = model::to_json(number);
    }
    return result;
}

auto edit_vector(const char *const id, json_value &value, const u32 count, const bool is_color) -> ui::EditResult
{
    std::array<f32, 4> numbers{};
    if (value.is_array() && value.size() == count)
    {
        std::ranges::transform(
            value, numbers.begin(), [](const json_value &number) { return model::to_f32(number).value_or(0.f); });
    }
    const std::span<f32> used{std::span{numbers}.first(count)};
    const ui::EditResult result{is_color ? ui::color_field(id, used.first<3>()) : ui::axis_fields(id, used, 0.02f)};
    if (result.changed)
    {
        value = json_value::array();
        std::ranges::transform(used, std::back_inserter(value), &model::to_json);
    }
    return result;
}

auto edit_matrix(const char *const id, json_value &value) -> ui::EditResult
{
    if (!value.is_array() || value.size() != 4)
    {
        value = json_value(std::array<std::array<u32, 4>, 4>{});
    }
    ui::EditResult result{};
    for (u32 row{0}; row < 4; ++row)
    {
        result |= edit_vector(std::format("{}{}", id, row).c_str(), value[row], 4, false);
    }
    return result;
}

auto edit_enum(const FieldInfo &field, const char *const id, json_value &value) -> ui::EditResult
{
    std::vector<std::string> names;
    if (field.enum_info != nullptr)
    {
        std::ranges::transform(
            field.enum_info->entries,
            std::back_inserter(names),
            [](const reflect::EnumEntry &entry) { return std::string{entry.name}; });
    }
    u32 selected{static_cast<u32>(std::ranges::find(names, text_of(value)) - names.begin())};
    const ui::EditResult result{ui::combo(id, names, selected)};
    if (result.changed)
    {
        value = names[selected];
    }
    return result;
}

auto edit_reference(
    const model::Project &project,
    const FieldInfo &field,
    const FieldType type,
    const char *const id,
    json_value &value) -> ui::EditResult
{
    const std::string text{text_of(value)};
    const std::vector<model::ReferenceTarget> targets{
        model::reference_targets(project.scenes[project.active_scene].scene, field, type)};
    std::vector<std::string> names{"None"};
    u32 selected{0};
    for (const model::ReferenceTarget &target : targets)
    {
        if (to_text(target.guid) == text)
        {
            selected = static_cast<u32>(names.size());
        }
        names.push_back(target.name);
    }
    const ui::EditResult result{ui::combo(id, names, selected)};
    if (result.changed)
    {
        value = selected == 0 ? std::string{} : to_text(targets[selected - 1].guid);
    }
    return result;
}

// By name, as game code says it. A name that no prefab has is kept until another is chosen.
auto edit_prefab_ref(const model::Project &project, const char *const id, json_value &value) -> ui::EditResult
{
    const std::string text{text_of(value)};
    std::vector<std::string> values{std::string{}};
    std::ranges::transform(project.prefabs, std::back_inserter(values), &model::Prefab::name);
    std::vector<std::string> names{values};
    names.front() = "None";
    u32 selected{static_cast<u32>(std::ranges::find(values, text) - values.begin())};
    if (selected == values.size())
    {
        values.push_back(text);
        names.push_back(text + " (missing)");
    }
    const ui::EditResult result{ui::combo(id, names, selected)};
    if (result.changed)
    {
        value = values[selected];
    }
    return result;
}

// Edits one value of the type: a field, or an element of one.
auto edit_value(
    const model::Project &project,
    const FieldInfo &field,
    const FieldType type,
    const char *const id,
    json_value &value) -> ui::EditResult
{
    switch (type)
    {
        case FieldType::boolean:
        {
            bool is_on{value.is_boolean() && value.get<bool>()};
            const ui::EditResult result{ui::checkbox(id, is_on)};
            if (result.changed)
            {
                value = is_on;
            }
            return result;
        }
        case FieldType::s32: return edit_integer<s32>(field, id, value);
        case FieldType::u32: return edit_integer<u32>(field, id, value);
        case FieldType::s64: return edit_s64(id, value);
        case FieldType::f32: return edit_f32(field, id, value);
        case FieldType::v2: return edit_vector(id, value, 2, false);
        case FieldType::v3: return edit_vector(id, value, 3, std::string_view{field.name}.ends_with("color"));
        case FieldType::v4: return edit_vector(id, value, 4, false);
        case FieldType::m4x4: return edit_matrix(id, value);
        case FieldType::enumeration: return edit_enum(field, id, value);
        case FieldType::entity:
        case FieldType::actor_ref:
        case FieldType::part_ref: return edit_reference(project, field, type, id, value);
        case FieldType::prefab_ref: return edit_prefab_ref(project, id, value);
        case FieldType::u64: // an s64 to drag can't hold all of them
        case FieldType::string: return edit_text(id, value);
        case FieldType::array:
        case FieldType::list: break; // they have no arrays as elements
    }
    return {};
}

// A row for each element, and buttons that add and remove the last one of a list.
auto edit_elements(const model::Project &project, const FieldInfo &field, json_value &value) -> ui::EditResult
{
    ui::EditResult result{};
    if (!value.is_array())
    {
        value = json_value::array();
    }
    if (field.type == FieldType::list)
    {
        const std::string plus{std::format("{}##add {}", ICON_LC_PLUS, field.name)};
        const std::string minus{std::format("{}##remove {}", ICON_LC_MINUS, field.name)};
        const bool is_added{ui::icon_button(plus.c_str(), "Add an element")};
        ui::same_line();
        const bool is_removed{ui::icon_button(minus.c_str(), "Remove the last element", !value.empty())};
        if (is_added)
        {
            value.push_back(json_value::parse(model::new_element(field), nullptr, false));
        }
        else if (is_removed)
        {
            value.erase(value.size() - 1);
        }
        result = {.changed = is_added || is_removed, .ended = is_added || is_removed};
    }
    else
    {
        ui::text(ui::Color::disabled, std::format("{} elements", value.size()));
    }
    for (size_t i{0}; i < value.size(); ++i)
    {
        ui::property_label(std::format("    [{}]", i));
        const std::string id{std::format("##{} {}", field.name, i)};
        result |= edit_value(project, field, field.element_type, id.c_str(), value[i]);
    }
    return result;
}

auto draw_field_row(
    model::EditorState &state,
    const model::Project &project,
    const model::FieldOwner &owner,
    const FieldInfo &field,
    const std::string *const stored,
    const std::string *const default_value) -> void
{
    bool must_reset{false};
    ui::property_label(model::field_label(field.name), field.meta.tooltip, stored != nullptr ? &must_reset : nullptr);
    const std::string *const text{stored != nullptr ? stored : default_value};
    json_value value = text != nullptr ? json_value::parse(*text, nullptr, false) : json_value{};
    ui::begin_disabled(field.meta.read_only);
    const bool has_elements{field.type == FieldType::array || field.type == FieldType::list};
    const ui::EditResult result{
        has_elements ? edit_elements(project, field, value)
                     : edit_value(project, field, field.type, std::format("##{}", field.name).c_str(), value)};
    ui::end_disabled();
    if (result.changed)
    {
        report(state, model::set_field(state, owner, field.name, model::to_compact_text(value)));
    }
    if (result.ended)
    {
        model::end_merge(state);
    }
    if (must_reset)
    {
        report(state, model::reset_field(state, owner, field.name));
    }
}

}

auto draw_field_rows(
    model::EditorState &state,
    const model::FieldOwner &owner,
    const std::string_view class_name,
    const std::vector<model::Field> &stored,
    const std::vector<model::Field> *const defaults) -> void
{
    if (!state.project)
    {
        return;
    }
    const std::vector<const FieldInfo *> fields{model::class_fields(class_name)};
    for (const FieldInfo *const field : fields)
    {
        if (model::is_content_id(class_name, field->name))
        {
            continue;
        }
        draw_field_row(
            state,
            *state.project,
            owner,
            *field,
            model::find_value(stored, field->name),
            defaults != nullptr ? model::find_value(*defaults, field->name) : nullptr);
    }
    // Values the class doesn't have: its library isn't built, or the field is gone. They stay in the file.
    for (const model::Field &field : stored)
    {
        if (std::ranges::none_of(fields, [&](const FieldInfo *info) { return info->name == field.name; }))
        {
            ui::property_label(model::field_label(field.name), "The class doesn't have this field now.");
            ui::text(ui::Color::disabled, field.value);
        }
    }
}

}
