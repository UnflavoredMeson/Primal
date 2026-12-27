// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "FieldValues.h"

#include "EngineAPI/Actor.h"
#include "Guid.h"
#include "JsonFile.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <system_error>
#include <utility>

namespace primal::editor::model
{
namespace
{

using reflect::FieldInfo;
using reflect::FieldType;
using check_result = std::expected<void, FieldError>;

// How many f32 a vector has; 0 for other types.
auto vector_size(const FieldType type) -> u32
{
    switch (type)
    {
        case FieldType::v2: return 2;
        case FieldType::v3: return 3;
        case FieldType::v4: return 4;
        default: return 0;
    }
}

template <class T>
auto load(const std::byte *const from) -> T
{
    T value{};
    std::memcpy(&value, from, sizeof(T));
    return value;
}

template <class T>
auto store(const T value, std::byte *const to) -> void
{
    std::memcpy(to, &value, sizeof(T));
}

template <class T>
auto integer_of(const json_value &json) -> std::expected<T, FieldError>
{
    if constexpr (sizeof(T) == sizeof(u64))
    {
        if (!json.is_string())
        {
            return std::unexpected{FieldError::wrong_type};
        }
        const auto &text{json.get_ref<const std::string &>()};
        T value{};
        const char *const end{text.data() + text.size()};
        const auto [read_to, error]{std::from_chars(text.data(), end, value)};
        if (error == std::errc::result_out_of_range)
        {
            return std::unexpected{FieldError::out_of_range};
        }
        if (error != std::errc{} || read_to != end)
        {
            return std::unexpected{FieldError::wrong_type};
        }
        return value;
    }
    else
    {
        if (!json.is_number_integer())
        {
            return std::unexpected{FieldError::wrong_type};
        }
        const bool fits{
            json.is_number_unsigned() ? std::in_range<T>(json.get<u64>()) : std::in_range<T>(json.get<s64>())};
        if (!fits)
        {
            return std::unexpected{FieldError::out_of_range};
        }
        return json.get<T>();
    }
}

auto entry_of(const FieldInfo &field, const json_value &json) -> std::expected<s64, FieldError>
{
    if (!json.is_string() || field.enum_info == nullptr)
    {
        return std::unexpected{FieldError::wrong_type};
    }
    const auto &name{json.get_ref<const std::string &>()};
    for (const reflect::EnumEntry &entry : field.enum_info->entries)
    {
        if (entry.name != nullptr && name == entry.name)
        {
            return entry.value;
        }
    }
    return std::unexpected{FieldError::unknown_entry};
}

template <class T>
auto check_limits(const FieldInfo &field, const T value) -> check_result
{
    // As f32, like the limits: 0.1 is less than 0.1f otherwise.
    const f32 number{static_cast<f32>(value)};
    if (number < field.meta.min || number > field.meta.max)
    {
        return std::unexpected{FieldError::out_of_range};
    }
    return {};
}

template <class T>
auto set_integer(const FieldInfo &field, const json_value &json, std::byte *const to) -> check_result
{
    const auto value{integer_of<T>(json)};
    if (!value)
    {
        return std::unexpected{value.error()};
    }
    if (const check_result checked{check_limits(field, *value)}; !checked)
    {
        return checked;
    }
    if (to != nullptr)
    {
        store(*value, to);
    }
    return {};
}

auto set_f32s(const FieldInfo &field, const json_value &json, const u32 count, std::byte *const to) -> check_result
{
    if (!json.is_array() || json.size() != count)
    {
        return std::unexpected{FieldError::wrong_type};
    }
    for (u32 i{0}; i < count; ++i)
    {
        const auto value{to_f32(json[i])};
        if (!value)
        {
            return std::unexpected{json[i].is_number() ? FieldError::out_of_range : FieldError::wrong_type};
        }
        if (const check_result checked{check_limits(field, *value)}; !checked)
        {
            return checked;
        }
        if (to != nullptr)
        {
            store(*value, to + (i * sizeof(f32)));
        }
    }
    return {};
}

// A prefab by its name, or by "#" and the name's hash: an object of the game has only that.
auto prefab_of(const std::string_view text) -> actor::PrefabRef
{
    u64 hash{0};
    const char *const end{text.data() + text.size()};
    if (text.starts_with('#'))
    {
        if (const auto [read_to, error]{std::from_chars(text.data() + 1, end, hash)};
            error == std::errc{} && read_to == end)
        {
            return actor::PrefabRef{hash};
        }
    }
    return actor::PrefabRef{text};
}

// Checks one value, and stores it when there is somewhere to store it.
auto set_single(const FieldInfo &field, const FieldType type, const json_value &json, std::byte *const to)
    -> check_result
{
    switch (type)
    {
        case FieldType::boolean:
            if (!json.is_boolean())
            {
                return std::unexpected{FieldError::wrong_type};
            }
            if (to != nullptr)
            {
                store(json.get<bool>(), to);
            }
            return {};
        case FieldType::s32: return set_integer<s32>(field, json, to);
        case FieldType::u32: return set_integer<u32>(field, json, to);
        case FieldType::s64: return set_integer<s64>(field, json, to);
        case FieldType::u64: return set_integer<u64>(field, json, to);
        case FieldType::f32: return set_f32s(field, json_value::array({json}), 1, to);
        case FieldType::v2:
        case FieldType::v3:
        case FieldType::v4: return set_f32s(field, json, vector_size(type), to);
        case FieldType::m4x4:
            if (!json.is_array() || json.size() != 4)
            {
                return std::unexpected{FieldError::wrong_type};
            }
            for (u32 row{0}; row < 4; ++row)
            {
                std::byte *const row_to{to != nullptr ? to + (row * 4 * sizeof(f32)) : nullptr};
                if (const check_result checked{set_f32s(field, json[row], 4, row_to)}; !checked)
                {
                    return checked;
                }
            }
            return {};
        case FieldType::entity:
        case FieldType::actor_ref:
        case FieldType::part_ref:
        {
            if (to != nullptr)
            {
                return std::unexpected{FieldError::is_reference};
            }
            const bool is_guid{
                json.is_string() && (json.get_ref<const std::string &>().empty() ||
                                     guid_from_text(json.get_ref<const std::string &>()).has_value())};
            return is_guid ? check_result{} : std::unexpected{FieldError::wrong_type};
        }
        case FieldType::prefab_ref:
            if (!json.is_string())
            {
                return std::unexpected{FieldError::wrong_type};
            }
            if (to != nullptr)
            {
                store(prefab_of(json.get_ref<const std::string &>()), to);
            }
            return {};
        case FieldType::enumeration:
        {
            const auto value{entry_of(field, json)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (to != nullptr)
            {
                // Both systems are little-endian: the low bytes come first.
                std::memcpy(to, &*value, std::min<size_t>(field.enum_info->size, sizeof(s64)));
            }
            return {};
        }
        default: return std::unexpected{FieldError::wrong_type};
    }
}

auto f32s_of(const std::byte *const from, const u32 count) -> std::expected<json_value, FieldError>
{
    json_value values = json_value::array();
    for (u32 i{0}; i < count; ++i)
    {
        const f32 value{load<f32>(from + (i * sizeof(f32)))};
        if (!std::isfinite(value))
        {
            return std::unexpected{FieldError::not_finite};
        }
        values.push_back(to_json(value));
    }
    return values;
}

auto entry_name(const FieldInfo &field, const std::byte *const from) -> std::expected<json_value, FieldError>
{
    if (field.enum_info == nullptr)
    {
        return std::unexpected{FieldError::wrong_type};
    }
    const size_t size{std::min<size_t>(field.enum_info->size, sizeof(s64))};
    for (const reflect::EnumEntry &entry : field.enum_info->entries)
    {
        if (entry.name != nullptr && std::memcmp(from, &entry.value, size) == 0)
        {
            return json_value(entry.name);
        }
    }
    return std::unexpected{FieldError::unknown_entry};
}

auto single_of(const FieldInfo &field, const FieldType type, const std::byte *const from)
    -> std::expected<json_value, FieldError>
{
    switch (type)
    {
        case FieldType::boolean: return load<bool>(from);
        case FieldType::s32: return load<s32>(from);
        case FieldType::u32: return load<u32>(from);
        case FieldType::s64: return std::to_string(load<s64>(from));
        case FieldType::u64: return std::to_string(load<u64>(from));
        case FieldType::f32:
            return f32s_of(from, 1).transform([](const json_value &values) -> json_value { return values[0]; });
        case FieldType::v2:
        case FieldType::v3:
        case FieldType::v4: return f32s_of(from, vector_size(type));
        case FieldType::m4x4:
        {
            json_value rows = json_value::array();
            for (u32 row{0}; row < 4; ++row)
            {
                auto values{f32s_of(from + (row * 4 * sizeof(f32)), 4)};
                if (!values)
                {
                    return values;
                }
                rows.push_back(*std::move(values));
            }
            return rows;
        }
        case FieldType::entity:
        case FieldType::actor_ref:
        case FieldType::part_ref: return std::unexpected{FieldError::is_reference};
        case FieldType::prefab_ref:
        {
            const actor::PrefabRef prefab{load<actor::PrefabRef>(from)};
            return prefab.is_set() ? std::format("#{}", prefab.name_hash()) : std::string{};
        }
        case FieldType::enumeration: return entry_name(field, from);
        default: return std::unexpected{FieldError::wrong_type};
    }
}

auto parse(const std::string_view text) -> json_value
{
    return json_value::parse(text, nullptr, false);
}

auto check_json(const FieldInfo &field, const json_value &json) -> check_result
{
    if (json.is_discarded())
    {
        return std::unexpected{FieldError::not_json};
    }
    if (field.type == FieldType::string)
    {
        return json.is_string() ? check_result{} : std::unexpected{FieldError::wrong_type};
    }
    if (field.type != FieldType::array && field.type != FieldType::list)
    {
        return set_single(field, field.type, json, nullptr);
    }
    if (!json.is_array() || (field.type == FieldType::array && json.size() != field.count))
    {
        return std::unexpected{FieldError::wrong_type};
    }
    for (const json_value &element : json)
    {
        if (const check_result checked{set_single(field, field.element_type, element, nullptr)}; !checked)
        {
            return checked;
        }
    }
    return {};
}

}

auto check_field(const FieldInfo &field, const std::string_view text) -> check_result
{
    return check_json(field, parse(text));
}

auto field_text(const FieldInfo &field, const void *const object) -> std::expected<std::string, FieldError>
{
    // The registry's functions take a mutable object; nothing is written here.
    void *const value{
        reflect::value_address(field, const_cast<void *>(object))}; // NOLINT(cppcoreguidelines-pro-type-const-cast)
    if (field.type == FieldType::string)
    {
        return to_compact_text(*static_cast<const std::string *>(value));
    }
    if (field.type != FieldType::array && field.type != FieldType::list)
    {
        return single_of(field, field.type, static_cast<const std::byte *>(value)).transform(to_compact_text);
    }
    const bool is_list{field.type == FieldType::list};
    const auto *const elements{static_cast<const std::byte *>(is_list ? field.list->data(value) : value)};
    const u32 count{is_list ? field.list->size(value) : field.count};
    json_value json = json_value::array();
    for (u32 i{0}; i < count; ++i)
    {
        auto element{single_of(field, field.element_type, elements + (static_cast<size_t>(i) * field.element_size))};
        if (!element)
        {
            return std::unexpected{element.error()};
        }
        json.push_back(*std::move(element));
    }
    return to_compact_text(json);
}

auto set_field(const FieldInfo &field, const std::string_view text, void *const object) -> check_result
{
    const json_value json = parse(text);
    if (const check_result checked{check_json(field, json)}; !checked)
    {
        return checked;
    }
    if (is_reference(field))
    {
        return std::unexpected{FieldError::is_reference};
    }
    void *const value{reflect::value_address(field, object)};
    if (field.type == FieldType::string)
    {
        *static_cast<std::string *>(value) = json.get<std::string>();
        return {};
    }
    if (field.type != FieldType::array && field.type != FieldType::list)
    {
        return set_single(field, field.type, json, static_cast<std::byte *>(value));
    }
    if (field.type == FieldType::list)
    {
        field.list->resize(value, static_cast<u32>(json.size()));
    }
    auto *const elements{static_cast<std::byte *>(field.type == FieldType::list ? field.list->data(value) : value)};
    for (size_t i{0}; i < json.size(); ++i)
    {
        if (const check_result stored{
                set_single(field, field.element_type, json[i], elements + (i * field.element_size))};
            !stored)
        {
            return stored;
        }
    }
    return {};
}

auto is_reference(const FieldInfo &field) -> bool
{
    const auto refers{
        [](const FieldType type)
        { return type == FieldType::entity || type == FieldType::actor_ref || type == FieldType::part_ref; }};
    return refers(field.type) || refers(field.element_type);
}

}
