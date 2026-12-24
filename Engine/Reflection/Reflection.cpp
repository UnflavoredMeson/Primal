// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../EngineAPI/Reflection.h"

#include "../Core/Log.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace primal::reflect
{
namespace
{

struct OwnedEnum
{
    std::string name;
    bool has_name{false};
    std::vector<reflect::EnumEntry> entries;
    std::vector<std::string> entry_names;
    std::vector<u8> has_entry_names;
    reflect::EnumInfo info{};
};

struct OwnedType
{
    std::string name;
    bool has_name{false};
    std::vector<reflect::FieldInfo> fields;
    std::vector<std::string> field_names;
    std::vector<u8> has_field_names;
    std::vector<std::string> tooltips;
    std::vector<u8> has_tooltips;
    std::vector<OwnedEnum> enums;
    std::vector<std::byte> default_value;
    reflect::TypeInfo info{};

    auto copy_from(const reflect::TypeInfo &source) -> void
    {
        has_name = source.name != nullptr;
        name = has_name ? source.name : "";
        fields.assign(source.fields.begin(), source.fields.end());
        field_names.resize(fields.size());
        has_field_names.resize(fields.size());
        tooltips.resize(fields.size());
        has_tooltips.resize(fields.size());
        enums.resize(fields.size());

        for (std::size_t index{0}; index < fields.size(); ++index)
        {
            const reflect::FieldInfo &source_field{source.fields[index]};
            reflect::FieldInfo &field{fields[index]};

            has_field_names[index] = source_field.name != nullptr;
            field_names[index] = has_field_names[index] ? source_field.name : "";
            field.name = has_field_names[index] ? field_names[index].c_str() : nullptr;

            has_tooltips[index] = source_field.meta.tooltip != nullptr;
            tooltips[index] = has_tooltips[index] ? source_field.meta.tooltip : "";
            field.meta.tooltip = has_tooltips[index] ? tooltips[index].c_str() : nullptr;

            if (source_field.enum_info != nullptr)
            {
                OwnedEnum &enumeration{enums[index]};
                const reflect::EnumInfo &source_enum{*source_field.enum_info};
                enumeration.has_name = source_enum.name != nullptr;
                enumeration.name = enumeration.has_name ? source_enum.name : "";
                enumeration.entries.assign(source_enum.entries.begin(), source_enum.entries.end());
                enumeration.entry_names.resize(enumeration.entries.size());
                enumeration.has_entry_names.resize(enumeration.entries.size());
                for (std::size_t entry_index{0}; entry_index < enumeration.entries.size(); ++entry_index)
                {
                    reflect::EnumEntry &entry{enumeration.entries[entry_index]};
                    const char *const source_entry_name{source_enum.entries[entry_index].name};
                    enumeration.has_entry_names[entry_index] = source_entry_name != nullptr;
                    enumeration.entry_names[entry_index] = source_entry_name != nullptr ? source_entry_name : "";
                    entry.name = enumeration.has_entry_names[entry_index] != 0
                                     ? enumeration.entry_names[entry_index].c_str()
                                     : nullptr;
                }
                enumeration.info = source_enum;
                enumeration.info.name = enumeration.has_name ? enumeration.name.c_str() : nullptr;
                enumeration.info.entries = enumeration.entries;
                field.enum_info = &enumeration.info;
            }

            if (source.kind == reflect::TypeKind::component)
            {
                field.address = nullptr;
            }
        }

        if (source.default_value != nullptr && source.size != 0)
        {
            default_value.resize(source.size);
            std::memcpy(default_value.data(), source.default_value, source.size);
        }
        else
        {
            default_value.clear();
        }

        info = source;
        info.name = has_name ? name.c_str() : nullptr;
        info.fields = fields;
        info.default_value = default_value.empty() ? nullptr : default_value.data();
    }
};

struct Registry
{
    std::mutex mutex;
    std::vector<const TypeInfo *> types;
    std::unordered_map<u64, u32> by_hash;
    std::unordered_map<u64, u32> by_class; // class_identity
    std::deque<OwnedType> owned_types;
    std::unordered_map<u32, OwnedType *> owned_by_index;
    u32 errors{0};
    bool loading_library{false};
};

auto registry() -> Registry &
{
    static Registry instance{};
    return instance;
}

}

auto register_type(const TypeInfo &info) -> u32
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    if (const auto found{types.by_hash.find(info.name_hash)}; found != types.by_hash.end())
    {
        const TypeInfo &registered{*types.types[found->second]};
        if ((info.identity != 0 && registered.identity != 0 && info.identity == registered.identity) ||
            &info == &registered)
        {
            if (types.loading_library)
            {
                if (const auto owned{types.owned_by_index.find(found->second)}; owned != types.owned_by_index.end())
                {
                    if (registered.kind == TypeKind::component &&
                        (registered.size != info.size || registered.alignment != info.alignment))
                    {
                        ++types.errors;
                        log::error(
                            log::Category::core,
                            "Reloaded component '{}' changed layout ({} bytes, alignment {} to {} bytes, alignment "
                            "{}).",
                            info.name == nullptr ? "<unnamed>" : info.name,
                            registered.size,
                            registered.alignment,
                            info.size,
                            info.alignment);
                        return found->second;
                    }
                    owned->second->copy_from(info);
                }
            }
            return found->second;
        }

        ++types.errors;
        log::error(
            log::Category::core,
            "Reflection type '{}' ({}) conflicts with registered type '{}' ({}).",
            info.name == nullptr ? "<unnamed>" : info.name,
            info.identity,
            registered.name == nullptr ? "<unnamed>" : registered.name,
            registered.identity);
        return u32_invalid_id;
    }

    if (types.types.size() >= u32_invalid_id)
    {
        ++types.errors;
        log::error(log::Category::core, "Reflection type registry has no remaining indices.");
        return u32_invalid_id;
    }

    const u32 index{static_cast<u32>(types.types.size())};
    if (types.loading_library)
    {
        OwnedType &owned{types.owned_types.emplace_back()};
        owned.copy_from(info);
        types.types.push_back(&owned.info);
        types.owned_by_index.emplace(index, &owned);
    }
    else
    {
        types.types.push_back(&info);
    }
    types.by_hash.emplace(info.name_hash, index);
    if (info.class_identity != 0)
    {
        types.by_class.emplace(info.class_identity, index);
    }
    return index;
}

auto find_type(const u64 hash) -> const TypeInfo *
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    const auto found{types.by_hash.find(hash)};
    return found == types.by_hash.end() ? nullptr : types.types[found->second];
}

auto find_type(const std::string_view name) -> const TypeInfo *
{
    const TypeInfo *const type{find_type(name_hash(name))};
    return type != nullptr && type->name != nullptr && name == type->name ? type : nullptr;
}

auto type_at(const u32 index) -> const TypeInfo *
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    return index < types.types.size() ? types.types[index] : nullptr;
}

auto type_count() -> u32
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    return static_cast<u32>(types.types.size());
}

auto registered_types() -> std::span<const TypeInfo *const>
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    return types.types;
}

auto registration_errors() -> u32
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    return types.errors;
}

auto begin_library_load() -> void
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    assert(!types.loading_library && "Game library loads cannot be nested.");
    types.loading_library = true;
}

auto end_library_load() -> void
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    assert(types.loading_library && "end_library_load() requires begin_library_load().");
    types.loading_library = false;
}

auto release_library_types() -> void
{
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    assert(!types.loading_library && "End the game library load before releasing its types.");
    for (OwnedType &owned : types.owned_types)
    {
        owned.info.create_game_script = nullptr;
        owned.info.spawn_actor = nullptr;
        owned.info.add_part = nullptr;
        owned.info.add_behavior = nullptr;
        for (reflect::FieldInfo &field : owned.fields)
        {
            field.address = nullptr;
            field.list = nullptr;
        }
    }
}

auto base_of(const TypeInfo &type) -> const TypeInfo *
{
    if (type.base_class == 0)
    {
        return nullptr;
    }
    Registry &types{registry()};
    const std::scoped_lock lock{types.mutex};
    const auto found{types.by_class.find(type.base_class)};
    return found == types.by_class.end() ? nullptr : types.types[found->second];
}

auto find_field(const TypeInfo &type, const std::string_view name) -> const FieldInfo *
{
    const FieldInfo *const field{find_field(type, name_hash(name))};
    return field != nullptr && field->name != nullptr && name == field->name ? field : nullptr;
}

auto find_field(const TypeInfo &type, const u64 hash) -> const FieldInfo *
{
    for (const TypeInfo *owner{&type}; owner != nullptr; owner = base_of(*owner))
    {
        const auto found{std::ranges::find(owner->fields, hash, &FieldInfo::name_hash)};
        if (found != owner->fields.end())
        {
            return &*found;
        }
    }
    return nullptr;
}

}
