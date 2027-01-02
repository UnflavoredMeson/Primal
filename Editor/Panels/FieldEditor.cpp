// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "FieldEditor.h"

#include "Layout.h"
#include "Model/AssetFile.h"
#include "Model/AssetLibrary.h"
#include "Model/ClassFields.h"
#include "Model/Guid.h"
#include "Model/JsonFile.h"
#include "Model/LogView.h"
#include "Model/SharedValues.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <iterator>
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

// A value of a field, or an element of one, while it is drawn.
struct EditedValue
{
    json_value &shared;      // null, or null elements, where the objects' values aren't the same; an edit writes here
    const json_value &start; // the last object's, where an edit starts
};

auto is_mixed(const EditedValue &value) -> bool
{
    return value.shared.is_null() && !value.start.is_null();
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
auto edit_integer(const FieldInfo &field, const char *const id, const EditedValue &value) -> ui::EditResult
{
    s64 number{value.start.is_number_integer() ? value.start.get<s64>() : 0};
    const auto [min, max]{integer_limits<T>(field)};
    const ui::EditResult result{ui::drag_integer(id, number, min, max)};
    if (result.changed)
    {
        value.shared = number;
    }
    return result;
}

// 64 bits are text in JSON, and stay whole: they never pass through a floating-point number.
auto edit_s64(const char *const id, const EditedValue &value) -> ui::EditResult
{
    const std::string text{text_of(value.start)};
    s64 number{0};
    std::from_chars(text.data(), text.data() + text.size(), number);
    const ui::EditResult result{ui::drag_integer(id, number)};
    if (result.changed)
    {
        value.shared = std::to_string(number);
    }
    return result;
}

auto edit_text(const char *const id, const EditedValue &value) -> ui::EditResult
{
    std::string text{text_of(value.start)};
    const ui::EditResult result{ui::text_field(id, text)};
    if (result.changed)
    {
        value.shared = text;
    }
    return result;
}

auto edit_f32(const FieldInfo &field, const char *const id, const EditedValue &value) -> ui::EditResult
{
    constexpr reflect::FieldMeta none{};
    const bool has_min{field.meta.min != none.min};
    const bool has_max{field.meta.max != none.max};
    f32 number{model::to_f32(value.start).value_or(0.f)};
    // A drag of 500 pixels goes through a limited range.
    const f32 speed{has_min && has_max ? (field.meta.max - field.meta.min) / 500.f : 0.02f};
    const ui::EditResult result{ui::drag_number(
        id, number, speed, has_min || has_max ? field.meta.min : 0.f, has_min || has_max ? field.meta.max : 0.f)};
    if (result.changed)
    {
        value.shared = model::to_json(number);
    }
    return result;
}

auto numbers_of(const json_value &value, const u32 count) -> std::array<f32, 4>
{
    std::array<f32, 4> numbers{};
    if (value.is_array() && value.size() == count)
    {
        std::ranges::transform(
            value, numbers.begin(), [](const json_value &number) { return model::to_f32(number).value_or(0.f); });
    }
    return numbers;
}

auto edit_color(const char *const id, const EditedValue &value) -> ui::EditResult
{
    std::array<f32, 4> numbers{numbers_of(value.start, 3)};
    const std::span<f32, 3> rgb{std::span{numbers}.first<3>()};
    const ui::EditResult result{ui::color_field(id, rgb)};
    if (result.changed)
    {
        value.shared = json_value::array();
        std::ranges::transform(rgb, std::back_inserter(value.shared), &model::to_json);
    }
    return result;
}

auto edit_vector(const char *const id, const EditedValue &value, const u32 count) -> ui::EditResult
{
    std::array<f32, 4> numbers{numbers_of(value.start, count)};
    if (!value.shared.is_array() || value.shared.size() != count)
    {
        value.shared = json_value::array();
        std::ranges::transform(std::span{numbers}.first(count), std::back_inserter(value.shared), &model::to_json);
    }
    u32 mixed{0};
    for (u32 i{0}; i < count; ++i)
    {
        mixed |= value.shared[i].is_null() ? 1u << i : 0u;
    }
    const ui::EditResult result{ui::axis_fields(id, std::span{numbers}.first(count), 0.02f, mixed)};
    for (u32 i{0}; i < count; ++i)
    {
        if ((result.axes & (1u << i)) != 0)
        {
            value.shared[i] = model::to_json(numbers.at(i));
        }
    }
    return result;
}

auto edit_matrix(const char *const id, const EditedValue &value) -> ui::EditResult
{
    const auto is_matrix{[](const json_value &matrix) { return matrix.is_array() && matrix.size() == 4; }};
    if (!is_matrix(value.shared) || !is_matrix(value.start))
    {
        value.shared = json_value(std::array<std::array<u32, 4>, 4>{});
    }
    const json_value start = is_matrix(value.start) ? value.start : value.shared;
    ui::EditResult result{};
    for (u32 row{0}; row < 4; ++row)
    {
        result |=
            edit_vector(std::format("{}{}", id, row).c_str(), {.shared = value.shared[row], .start = start[row]}, 4);
    }
    return result;
}

auto edit_enum(const FieldInfo &field, const char *const id, const EditedValue &value) -> ui::EditResult
{
    std::vector<std::string> names;
    if (field.enum_info != nullptr)
    {
        std::ranges::transform(
            field.enum_info->entries,
            std::back_inserter(names),
            [](const reflect::EnumEntry &entry) { return std::string{entry.name}; });
    }
    u32 selected{static_cast<u32>(std::ranges::find(names, text_of(value.start)) - names.begin())};
    const ui::EditResult result{ui::combo(id, names, selected)};
    if (result.changed)
    {
        value.shared = names[selected];
    }
    return result;
}

auto edit_reference(
    const model::Project &project,
    const FieldInfo &field,
    const FieldType type,
    const char *const id,
    const EditedValue &value) -> ui::EditResult
{
    const std::string text{text_of(value.start)};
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
        value.shared = selected == 0 ? std::string{} : to_text(targets[selected - 1].guid);
    }
    return result;
}

// By name, as game code says it. A name that no prefab has is kept until another is chosen.
auto edit_prefab_ref(const model::Project &project, const char *const id, const EditedValue &value) -> ui::EditResult
{
    const std::string text{text_of(value.start)};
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
        value.shared = values[selected];
    }
    return result;
}

// Edits one value of the type: a field, or an element of one.
auto edit_plain_value(
    const model::Project &project,
    const FieldInfo &field,
    const FieldType type,
    const char *const id,
    const EditedValue &value) -> ui::EditResult
{
    switch (type)
    {
        case FieldType::boolean:
        {
            bool is_on{value.start.is_boolean() && value.start.get<bool>()};
            const ui::EditResult result{ui::checkbox(id, is_on)};
            if (result.changed)
            {
                value.shared = is_on;
            }
            return result;
        }
        case FieldType::s32: return edit_integer<s32>(field, id, value);
        case FieldType::u32: return edit_integer<u32>(field, id, value);
        case FieldType::s64: return edit_s64(id, value);
        case FieldType::f32: return edit_f32(field, id, value);
        case FieldType::v2: return edit_vector(id, value, 2);
        case FieldType::v3: return model::is_color(field, type) ? edit_color(id, value) : edit_vector(id, value, 3);
        case FieldType::v4: return edit_vector(id, value, 4);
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

auto edit_value(
    const model::Project &project,
    const FieldInfo &field,
    const FieldType type,
    const char *const id,
    const EditedValue &value) -> ui::EditResult
{
    ui::begin_mixed(is_mixed(value));
    const ui::EditResult result{edit_plain_value(project, field, type, id, value)};
    ui::end_mixed();
    return result;
}

// A row for each element, and buttons that add and remove the last one of a list.
auto edit_elements(const model::Project &project, const FieldInfo &field, const EditedValue &value) -> ui::EditResult
{
    if (is_mixed(value))
    {
        ui::text(ui::Color::disabled, "Different numbers of elements");
        return {};
    }
    ui::EditResult result{};
    json_value &elements{value.shared};
    if (!elements.is_array())
    {
        elements = json_value::array();
    }
    if (field.type == FieldType::list)
    {
        const std::string plus{std::format("{}##add {}", ICON_LC_PLUS, field.name)};
        const std::string minus{std::format("{}##remove {}", ICON_LC_MINUS, field.name)};
        const bool is_added{ui::icon_button(plus.c_str(), "Add an element")};
        ui::same_line();
        const bool is_removed{ui::icon_button(minus.c_str(), "Remove the last element", !elements.empty())};
        if (is_added)
        {
            elements.push_back(json_value::parse(model::new_element(field), nullptr, false));
        }
        else if (is_removed)
        {
            elements.erase(elements.size() - 1);
        }
        result = {.changed = is_added || is_removed, .ended = is_added || is_removed};
    }
    else
    {
        ui::text(ui::Color::disabled, std::format("{} elements", elements.size()));
    }
    // One that was just added is drawn in the next frame.
    for (size_t i{0}; i < std::min(elements.size(), value.start.size()); ++i)
    {
        ui::property_label(std::format("    [{}]", i));
        const std::string id{std::format("##{} {}", field.name, i)};
        result |= edit_value(
            project, field, field.element_type, id.c_str(), {.shared = elements[i], .start = value.start[i]});
    }
    return result;
}

auto draw_field_row(
    model::EditorState &state,
    const model::Project &project,
    const FieldInfo &field,
    const std::span<const FieldSource> sources) -> void
{
    std::vector<json_value> values;
    values.reserve(sources.size());
    bool is_stored{false};
    for (const FieldSource &source : sources)
    {
        const std::string *const stored{model::find_value(source.stored, field.name)};
        const std::string *const text{stored != nullptr ? stored : model::find_value(source.defaults, field.name)};
        is_stored = is_stored || stored != nullptr;
        values.push_back(text != nullptr ? json_value::parse(*text, nullptr, false) : json_value{});
    }
    bool must_reset{false};
    ui::property_label(model::field_label(field.name), field.meta.tooltip, is_stored ? &must_reset : nullptr);
    const json_value before = model::shared_value(field, values);
    json_value after = before;
    ui::begin_disabled(field.meta.read_only);
    const bool has_elements{field.type == FieldType::array || field.type == FieldType::list};
    const EditedValue edited{.shared = after, .start = values.back()};
    const ui::EditResult result{
        has_elements ? edit_elements(project, field, edited)
                     : edit_value(project, field, field.type, std::format("##{}", field.name).c_str(), edited)};
    ui::end_disabled();
    if (result.changed)
    {
        std::vector<model::FieldChange> changes;
        changes.reserve(sources.size());
        for (size_t i{0}; i < sources.size(); ++i)
        {
            changes.push_back(
                {.owner = sources[i].owner,
                 .value = model::to_compact_text(model::with_change(values[i], before, after))});
        }
        report(state, model::set_fields(state, changes, field.name));
    }
    if (result.ended)
    {
        model::end_merge(state);
    }
    if (must_reset)
    {
        std::vector<model::FieldOwner> owners;
        std::ranges::transform(sources, std::back_inserter(owners), &FieldSource::owner);
        report(state, model::reset_fields(state, owners, field.name));
    }
}

// What the list and its button call an asset.
auto asset_name(const model::LibraryAsset &asset) -> std::string_view
{
    return std::string_view{asset.path}.substr(0, asset.path.size() - model::asset_extension.size());
}

auto asset_title(const model::EditorState &state, const model::Guid &guid) -> std::string
{
    if (!guid.is_valid())
    {
        return "None";
    }
    const model::LibraryAsset *const asset{state.assets.library.find(guid)};
    if (asset == nullptr)
    {
        const bool is_library_behind{state.assets.scan || state.assets.is_scan_wanted};
        return is_library_behind ? std::string{} : ICON_LC_TRIANGLE_ALERT " Missing";
    }
    return asset->problem ? std::format(ICON_LC_TRIANGLE_ALERT " {}", asset_name(*asset))
                          : std::string{asset_name(*asset)};
}

// The list of all assets of the kind, with a text to filter it. The one that was chosen, in the frame it was.
auto draw_asset_list(model::EditorState &state, const model::AssetKind kind, const std::optional<model::Guid> &current)
    -> std::optional<model::Guid>
{
    std::optional<model::Guid> chosen;
    static_cast<void>(ui::live_text_field("##filter", state.asset_filter, "Search", 0.f));
    if (state.asset_filter.empty() &&
        ui::list_row({.id = "none", .title = "None", .detail = {}, .note = {}, .is_selected = current == model::Guid{}})
            .is_clicked)
    {
        chosen = model::Guid{};
    }
    std::vector<const model::LibraryAsset *> assets;
    for (const model::LibraryAsset &asset : state.assets.library.assets())
    {
        if (asset.info.kind == kind && asset.info.guid.is_valid() && asset.hidden_by.empty() &&
            model::contains_ignoring_case(asset_name(asset), state.asset_filter))
        {
            assets.push_back(&asset);
        }
    }
    ui::clipped_rows(
        static_cast<u32>(assets.size()),
        [&](const u32 index)
        {
            const model::LibraryAsset &asset{*assets[index]};
            const ui::RowResult row{ui::list_row(
                {.id = asset.path,
                 .title = std::string{asset_name(asset)},
                 .detail = {},
                 .note = {},
                 .is_selected = asset.info.guid == current,
                 .is_dimmed = asset.problem.has_value()})};
            if (row.is_clicked)
            {
                chosen = asset.info.guid;
            }
        });
    if (assets.empty())
    {
        ui::text(ui::Color::disabled, state.asset_filter.empty() ? "Import one first." : "Nothing has this name.");
    }
    return chosen;
}

auto draw_asset_row(
    model::EditorState &state,
    const FieldInfo &field,
    const model::AssetKind kind,
    const std::span<const FieldSource> sources) -> void
{
    const auto asset_in{
        [&](const FieldSource &source) -> model::Guid
        {
            const auto found{std::ranges::find(source.assets, std::string_view{field.name}, &model::AssetField::name)};
            return found != source.assets.end() && !found->assets.empty() ? found->assets.front() : model::Guid{};
        }};
    const model::Guid current{asset_in(sources.back())};
    const bool is_same{std::ranges::all_of(sources, [&](const FieldSource &s) { return asset_in(s) == current; })};
    const bool is_set{std::ranges::any_of(
        sources, [&](const FieldSource &source) { return !source.is_from_prefab && asset_in(source).is_valid(); })};
    bool must_reset{false};
    bool was_opened{false};
    std::optional<model::Guid> chosen;
    ui::property_label(model::field_label(field.name), "An asset of the project", is_set ? &must_reset : nullptr);
    ui::begin_mixed(!is_same);
    const bool is_open{ui::begin_dropdown(
        std::format("##{}", field.name).c_str(), asset_title(state, current).c_str(), 0.f, &was_opened)};
    ui::end_mixed();
    if (is_open)
    {
        if (was_opened)
        {
            state.asset_filter.clear();
        }
        chosen = draw_asset_list(state, kind, is_same ? std::optional{current} : std::nullopt);
        ui::end_dropdown();
    }
    if (must_reset)
    {
        chosen = model::Guid{};
    }
    if (chosen)
    {
        std::vector<model::FieldOwner> owners;
        std::ranges::transform(sources, std::back_inserter(owners), &FieldSource::owner);
        report(state, model::set_assets(state, owners, field.name, *chosen));
    }
}

}

auto draw_field_rows(
    model::EditorState &state,
    const std::string_view class_name,
    const std::span<const FieldSource> sources) -> void
{
    if (!state.project || sources.empty())
    {
        return;
    }
    const std::vector<const FieldInfo *> fields{model::class_fields(class_name)};
    for (const FieldInfo *const field : fields)
    {
        if (const auto kind{model::asset_kind_of(class_name, field->name)})
        {
            draw_asset_row(state, *field, *kind, sources);
        }
        else if (!model::is_content_id(class_name, field->name))
        {
            draw_field_row(state, *state.project, *field, sources);
        }
    }
    if (sources.size() > 1)
    {
        return;
    }
    // Values the class doesn't have: its library isn't built, or the field is gone. They stay in the file.
    for (const model::Field &field : sources.front().stored)
    {
        if (std::ranges::none_of(fields, [&](const FieldInfo *info) { return info->name == field.name; }))
        {
            ui::property_label(model::field_label(field.name), "The class doesn't have this field now.");
            ui::text(ui::Color::disabled, field.value);
        }
    }
}

}
