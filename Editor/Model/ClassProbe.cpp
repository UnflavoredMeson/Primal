// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ClassProbe.h"

#include "ECS/Ecs.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/Reflection.h"
#include "FieldValues.h"
#include "JsonFile.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace primal::editor::model
{
namespace
{

// A reference of a probe names something that is gone right after: it reads as none.
auto default_text(const reflect::FieldInfo &field, const void *const object) -> std::optional<std::string>
{
    if (!is_reference(field))
    {
        auto text{field_text(field, object)};
        return text ? std::optional{*std::move(text)} : std::nullopt;
    }
    switch (field.type)
    {
        case reflect::FieldType::list: return "[]";
        case reflect::FieldType::array: return to_compact_text(json_value(std::vector<std::string>(field.count)));
        default: return R"("")";
    }
}

auto read_fields(const reflect::TypeInfo &type, const void *const object) -> std::vector<Field>
{
    const reflect::TypeInfo *const base{reflect::base_of(type)};
    std::vector<Field> fields{base != nullptr ? read_fields(*base, object) : std::vector<Field>{}};
    for (const reflect::FieldInfo &field : type.fields)
    {
        if (auto text{default_text(field, object)})
        {
            fields.push_back({.name = field.name, .value = *std::move(text)});
        }
    }
    return fields;
}

auto is_scene_component(const reflect::TypeInfo &type) -> bool
{
    return type.kind == reflect::TypeKind::component && type.saved &&
           !std::string_view{type.name}.starts_with("transform::");
}

auto probe_part(const actor::Part &part) -> ProbedPart
{
    ProbedPart probed{
        .name = std::string{part.name()},
        .class_name = std::string{part.class_name()},
        .parent_name = std::string{part.is_root() ? std::string_view{} : part.parent()->name()},
        .transform =
            {.position = part.local_position(),
             .rotation_degrees = euler_degrees_of(part.local_rotation()),
             .scale = part.local_scale()},
        .components = {}};
    const ecs::World &world{game_entity::world()};
    const ecs::entity_id entity{part.entity().get_id()};
    for (u32 component{0}; component < ecs::max_component_types; ++component)
    {
        const void *const data{world.get(entity, component)};
        const reflect::TypeInfo *const type{data != nullptr ? ecs::component_type(component) : nullptr};
        if (type != nullptr && is_scene_component(*type))
        {
            probed.components.push_back({.type = type->name, .defaults = read_fields(*type, data)});
        }
    }
    std::ranges::sort(probed.components, {}, &ProbedComponent::type);
    return probed;
}

// `actor` is an instance of the class, or a plain actor to add one to.
auto probe_with(const reflect::TypeInfo &type, actor::Actor &actor) -> std::optional<ProbedClass>
{
    ProbedClass probed{};
    if (type.kind == reflect::TypeKind::part)
    {
        const actor::Part *const part{actor.add_part_by_type(type, "Probe")};
        if (part == nullptr)
        {
            return std::nullopt;
        }
        probed.defaults = read_fields(type, part);
        probed.parts.push_back(probe_part(*part));
        probed.parts.front().parent_name.clear();
    }
    else if (type.kind == reflect::TypeKind::behavior)
    {
        const actor::Behavior *const behavior{actor.add_behavior_by_type(type)};
        if (behavior == nullptr)
        {
            return std::nullopt;
        }
        probed.defaults = read_fields(type, behavior);
    }
    else
    {
        probed.defaults = read_fields(type, &actor);
        std::ranges::transform(
            actor.parts(), std::back_inserter(probed.parts), [](const actor::Part *part) { return probe_part(*part); });
    }
    return probed;
}

auto can_be_made(const reflect::TypeInfo &type) -> bool
{
    return type.spawn_actor != nullptr || type.add_part != nullptr || type.add_behavior != nullptr;
}

auto probe(const reflect::TypeInfo &type) -> std::optional<ProbedClass>
{
    if (!can_be_made(type))
    {
        return std::nullopt;
    }
    const std::vector<actor::Actor *> others{actor::find_actors<actor::Actor>()};
    constexpr actor::SpawnInfo info{.name = "Probe"};
    const actor::ActorRef<actor::Actor> actor{
        type.kind == reflect::TypeKind::actor ? actor::spawn_by_type(type, info) : actor::spawn(info)};
    std::optional<ProbedClass> probed;
    if (actor.get() != nullptr)
    {
        probed = probe_with(type, *actor.get());
    }
    // The class's constructors may have spawned more actors.
    for (const actor::Actor *const made : actor::find_actors<actor::Actor>())
    {
        if (!std::ranges::contains(others, made))
        {
            made->destroy();
        }
    }
    return probed;
}

template <class T>
using cache = std::map<std::string, std::optional<T>, std::less<>>;

struct Caches
{
    cache<ProbedClass> classes;
    cache<std::vector<Field>> components;
};

auto caches() -> Caches &
{
    static Caches instance;
    return instance;
}

// What the cache has under the name, or else what `make` returns for the registered type of that name.
template <class T, class Make>
auto cached(cache<T> &known, const std::string_view name, const Make &make) -> const T *
{
    auto found{known.find(name)};
    if (found == known.end())
    {
        const reflect::TypeInfo *const type{reflect::find_type(name)};
        found = known.emplace(std::string{name}, type != nullptr ? make(*type) : std::nullopt).first;
    }
    return found->second ? &*found->second : nullptr;
}

template <class Predicate>
auto names_of(const Predicate &is_wanted) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const reflect::TypeInfo *const type : reflect::registered_types())
    {
        if (type != nullptr && is_wanted(*type))
        {
            names.emplace_back(type->name);
        }
    }
    std::ranges::sort(names);
    return names;
}

}

auto probe_class(const std::string_view class_name) -> const ProbedClass *
{
    return cached(caches().classes, class_name, probe);
}

auto component_defaults(const std::string_view type) -> const std::vector<Field> *
{
    return cached(
        caches().components,
        type,
        [](const reflect::TypeInfo &info) -> std::optional<std::vector<Field>>
        {
            return is_scene_component(info) && info.default_value != nullptr
                       ? std::optional{read_fields(info, info.default_value)}
                       : std::nullopt;
        });
}

auto clear_class_cache() -> void
{
    caches() = {};
}

auto actor_classes() -> std::vector<std::string>
{
    return names_of([](const reflect::TypeInfo &type) { return type.spawn_actor != nullptr; });
}

auto part_classes() -> std::vector<std::string>
{
    return names_of([](const reflect::TypeInfo &type) { return type.add_part != nullptr; });
}

auto behavior_classes() -> std::vector<std::string>
{
    return names_of([](const reflect::TypeInfo &type) { return type.add_behavior != nullptr; });
}

auto component_types() -> std::vector<std::string>
{
    return names_of(is_scene_component);
}

}
