// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "SharedValues.h"

#include "ClassFields.h"
#include "ClassProbe.h"
#include "PartComponents.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

namespace primal::editor::model
{
namespace
{

// `a` with null where `b` is another. `depth`: how many levels of arrays have elements that may differ alone.
auto shared_of(json_value a, const json_value &b, const u32 depth) -> json_value
{
    if (a == b)
    {
        return a;
    }
    if (depth == 0 || !a.is_array() || !b.is_array() || a.size() != b.size())
    {
        return {};
    }
    for (size_t i{0}; i < a.size(); ++i)
    {
        a[i] = shared_of(std::move(a[i]), b[i], depth - 1);
    }
    return a;
}

auto depth_of(const reflect::FieldInfo &field, const reflect::FieldType type) -> u32
{
    using enum reflect::FieldType;
    switch (type)
    {
        case v2:
        case v3:
        case v4: return is_color(field, type) ? 0 : 1;
        case m4x4: return 2;
        case array:
        case list: return 1 + depth_of(field, field.element_type);
        default: return 0;
    }
}

// The place of the behavior number `count` of the class, counted from 0.
auto index_of(const Actor &actor, const std::string_view class_name, u32 count) -> std::optional<u32>
{
    for (u32 i{0}; i < actor.behaviors.size(); ++i)
    {
        if (actor.behaviors[i].class_name == class_name && count-- == 0)
        {
            return i;
        }
    }
    return std::nullopt;
}

}

auto shared_value(const reflect::FieldInfo &field, const std::span<const json_value> values) -> json_value
{
    if (values.empty())
    {
        return {};
    }
    const u32 depth{depth_of(field, field.type)};
    json_value shared = values.front();
    for (const json_value &value : values.subspan(1))
    {
        shared = shared_of(std::move(shared), value, depth);
    }
    return shared;
}

auto with_change(json_value value, const json_value &shared_before, const json_value &shared_after) -> json_value
{
    if (shared_before == shared_after)
    {
        return value;
    }
    if (!value.is_array() || !shared_before.is_array() || !shared_after.is_array())
    {
        return shared_after;
    }
    while (value.size() > shared_after.size())
    {
        value.erase(value.size() - 1);
    }
    for (size_t i{0}; i < shared_after.size(); ++i)
    {
        if (i >= value.size())
        {
            value.push_back(shared_after[i]);
        }
        else if (i < shared_before.size())
        {
            value[i] = with_change(std::move(value[i]), shared_before[i], shared_after[i]);
        }
    }
    return value;
}

auto component_types_of(const Actor &actor, const Part &part) -> std::vector<std::string>
{
    std::vector<std::string> types;
    if (const ProbedPart *const made{made_part(actor, part)})
    {
        std::ranges::transform(made->components, std::back_inserter(types), &ProbedComponent::type);
    }
    for (const Component &component : part.components)
    {
        if (!std::ranges::contains(types, component.type))
        {
            types.push_back(component.type);
        }
    }
    return types;
}

auto shared_components(const std::span<const Actor> actors) -> std::vector<std::string>
{
    if (actors.empty())
    {
        return {};
    }
    std::vector<std::string> shared{component_types_of(actors.back(), actors.back().parts.front())};
    for (const Actor &actor : actors.first(actors.size() - 1))
    {
        const std::vector<std::string> types{component_types_of(actor, actor.parts.front())};
        std::erase_if(shared, [&](const std::string &type) { return !std::ranges::contains(types, type); });
    }
    return shared;
}

auto shared_behaviors(const std::span<const Actor> actors) -> std::vector<SharedBehavior>
{
    std::vector<SharedBehavior> shared;
    if (actors.empty())
    {
        return shared;
    }
    const std::vector<Behavior> &behaviors{actors.back().behaviors};
    for (auto behavior{behaviors.begin()}; behavior != behaviors.end(); ++behavior)
    {
        const std::string &class_name{behavior->class_name};
        const u32 count{
            static_cast<u32>(std::ranges::count(behaviors.begin(), behavior, class_name, &Behavior::class_name))};
        SharedBehavior found{.class_name = class_name, .indices = {}};
        found.indices.reserve(actors.size());
        for (const Actor &actor : actors)
        {
            if (const auto index{index_of(actor, class_name, count)})
            {
                found.indices.push_back(*index);
            }
        }
        if (found.indices.size() == actors.size())
        {
            shared.push_back(std::move(found));
        }
    }
    return shared;
}

}
