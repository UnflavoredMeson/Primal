// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../EngineAPI/Reflection.h"

#include "../Core/Log.h"

#include <algorithm>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace primal::reflect
{
namespace
{

struct Registry
{
    std::mutex mutex;
    std::vector<const TypeInfo *> types;
    std::unordered_map<u64, u32> by_hash;
    u32 errors{0};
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
            return found->second;
        }

        ++types.errors;
        log::error(
            log::Category::core,
            "Reflection type '{}' conflicts with registered type '{}'.",
            info.name == nullptr ? "<unnamed>" : info.name,
            registered.name == nullptr ? "<unnamed>" : registered.name);
        return u32_invalid_id;
    }

    if (types.types.size() >= u32_invalid_id)
    {
        ++types.errors;
        log::error(log::Category::core, "Reflection type registry has no remaining indices.");
        return u32_invalid_id;
    }

    const u32 index{static_cast<u32>(types.types.size())};
    types.types.push_back(&info);
    types.by_hash.emplace(info.name_hash, index);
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

auto find_field(const TypeInfo &type, const std::string_view name) -> const FieldInfo *
{
    const u64 hash{name_hash(name)};
    const auto found{std::find_if(
        type.fields.begin(),
        type.fields.end(),
        [hash, name](const FieldInfo &field)
        { return field.name_hash == hash && field.name != nullptr && name == field.name; })};
    return found == type.fields.end() ? nullptr : &*found;
}

auto find_field(const TypeInfo &type, const u64 hash) -> const FieldInfo *
{
    const auto found{std::find_if(
        type.fields.begin(), type.fields.end(), [hash](const FieldInfo &field) { return field.name_hash == hash; })};
    return found == type.fields.end() ? nullptr : &*found;
}

}
