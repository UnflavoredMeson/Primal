// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Prefab.h"

#include "../Components/Entity.h"
#include "../Components/Transform.h"
#include "../ECS/Ecs.h"
#include "References.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <iterator>
#include <span>
#include <unordered_map>
#include <utility>

namespace primal::actor
{
namespace prefab
{
namespace
{

using reflect::FieldInfo;
using reflect::FieldType;

constexpr game_entity::EntityId no_entity{id::invalid_id};

// --- Field values ---

// The entities of a record's parts, in the record's order: what the indices of its references stand for.
using part_entities = std::span<const game_entity::EntityId>;

auto has_elements(const FieldType type) -> bool
{
    return type == FieldType::array || type == FieldType::list;
}

auto is_reference(const FieldInfo &field) -> bool
{
    const FieldType type{has_elements(field.type) ? field.element_type : field.type};
    return type == FieldType::entity || type == FieldType::actor_ref || type == FieldType::part_ref;
}

auto part_index(const FieldInfo &field, const std::byte *const from, const part_entities entities) -> u32
{
    game_entity::EntityId entity{reference_entity(field, from)};
    if (field.type == FieldType::entity || field.element_type == FieldType::entity)
    {
        game_entity::Entity value{};
        std::memcpy(&value, from, sizeof(value));
        entity = value.get_id();
    }
    const auto found{std::ranges::find(entities, entity)};
    return id::is_valid(entity) && found != entities.end() ? static_cast<u32>(found - entities.begin())
                                                           : u32_invalid_id;
}

auto set_part(const FieldInfo &field, std::byte *const to, const game_entity::EntityId entity) -> void
{
    if (field.type == FieldType::entity || field.element_type == FieldType::entity)
    {
        const game_entity::Entity value{entity};
        std::memcpy(to, &value, sizeof(value));
        return;
    }
    // A part whose class is gone was made as another one, and can't be referred to as its old class.
    if (!set_reference(field, to, entity).has_value())
    {
        static_cast<void>(set_reference(field, to, no_entity).has_value());
    }
}

auto read_value(const FieldInfo &field, const void *const object, const part_entities entities) -> FieldValue
{
    FieldValue value{.name = field.name, .type = field.type, .element_type = field.element_type};
    // The registry's functions take a mutable object; nothing is written here.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
    void *const address{reflect::value_address(field, const_cast<void *>(object))};
    if (field.type == FieldType::string)
    {
        const std::string &text{*static_cast<const std::string *>(address)};
        const std::span<const std::byte> bytes{std::as_bytes(std::span{text})};
        value.count = static_cast<u32>(text.size());
        value.bytes.assign(bytes.begin(), bytes.end());
        return value;
    }

    const bool is_list{field.type == FieldType::list};
    value.count = is_list ? field.list->size(address) : field.count;
    const auto *const elements{static_cast<const std::byte *>(is_list ? field.list->data(address) : address)};
    if (!is_reference(field))
    {
        value.bytes.assign(elements, elements + (static_cast<size_t>(value.count) * field.element_size));
        return value;
    }
    value.bytes.resize(value.count * sizeof(u32));
    for (size_t i{0}; i < value.count; ++i)
    {
        const u32 index{part_index(field, elements + (i * field.element_size), entities)};
        std::memcpy(value.bytes.data() + (i * sizeof(index)), &index, sizeof(index));
    }
    return value;
}

// False, and nothing changes, when the field can't hold such a value.
auto write_value(const FieldInfo &field, void *const object, const FieldValue &value, const part_entities entities)
    -> bool
{
    const bool is_text{field.type == FieldType::string};
    const bool is_list{field.type == FieldType::list};
    const size_t saved_size{is_text ? 1 : is_reference(field) ? sizeof(u32) : field.element_size};
    if (value.type != field.type || value.element_type != field.element_type ||
        value.bytes.size() != value.count * saved_size || (!is_text && !is_list && value.count != field.count))
    {
        return false;
    }
    void *const address{reflect::value_address(field, object)};
    if (is_text)
    {
        static_cast<std::string *>(address)->assign(
            reinterpret_cast<const char *>(value.bytes.data()), value.bytes.size());
        return true;
    }
    if (is_list)
    {
        field.list->resize(address, value.count);
    }
    if (value.bytes.empty())
    {
        return true;
    }
    auto *const elements{static_cast<std::byte *>(is_list ? field.list->data(address) : address)};
    if (!is_reference(field))
    {
        std::memcpy(elements, value.bytes.data(), value.bytes.size());
        return true;
    }
    for (size_t i{0}; i < value.count; ++i)
    {
        u32 index{0};
        std::memcpy(&index, value.bytes.data() + (i * sizeof(index)), sizeof(index));
        set_part(field, elements + (i * field.element_size), index < entities.size() ? entities[index] : no_entity);
    }
    return true;
}

// Those of the base classes first.
auto read_fields(const reflect::TypeInfo *const type, const void *const object, const part_entities entities)
    -> std::vector<FieldValue>
{
    if (type == nullptr)
    {
        return {};
    }
    std::vector<FieldValue> values{read_fields(reflect::base_of(*type), object, entities)};
    std::ranges::transform(
        type->fields,
        std::back_inserter(values),
        [&](const FieldInfo &field) { return read_value(field, object, entities); });
    return values;
}

auto write_fields(
    const Actor &actor,
    const reflect::TypeInfo &type,
    void *const object,
    const std::vector<FieldValue> &values,
    const part_entities entities) -> void
{
    for (const FieldValue &value : values)
    {
        const FieldInfo *const field{reflect::find_field(type, value.name)};
        if (field == nullptr || !write_value(*field, object, value, entities))
        {
            actor.log_warning("{} has no field {} of the type that its prefab saved", type.name, value.name);
        }
    }
}

// --- Components ---

// A part's own transform is in its record.
auto is_transform(const u32 component) -> bool
{
    return component == ecs::component_id<transform::Position>() ||
           component == ecs::component_id<transform::Rotation>() || component == ecs::component_id<transform::Scale>();
}

auto read_components(const Part &part, const part_entities entities) -> std::vector<ComponentRecord>
{
    std::vector<ComponentRecord> components;
    const ecs::World &world{game_entity::world()};
    const ecs::entity_id entity{part.entity().get_id()};
    for (u32 component{0}; component < ecs::max_component_types; ++component)
    {
        const void *const data{world.get(entity, component)};
        const reflect::TypeInfo *const type{data != nullptr ? ecs::component_type(component) : nullptr};
        if (type != nullptr && type->saved && !is_transform(component))
        {
            components.push_back({.type_name = type->name, .fields = read_fields(type, data, entities)});
        }
    }
    return components;
}

auto write_components(const Part &part, const std::vector<ComponentRecord> &components, const part_entities entities)
    -> void
{
    ecs::World &world{game_entity::world()};
    const ecs::entity_id entity{part.entity().get_id()};
    for (const ComponentRecord &saved : components)
    {
        const u32 component{ecs::find_component(reflect::name_hash(saved.type_name))};
        const reflect::TypeInfo *const type{component != u32_invalid_id ? ecs::component_type(component) : nullptr};
        const void *const current{world.get(entity, component)};
        const void *const start{current == nullptr && type != nullptr ? type->default_value : current};
        if (type == nullptr || start == nullptr)
        {
            part.owner().log_warning(
                "the part {} is made without its {}: the game has no such component", part.name(), saved.type_name);
            continue;
        }
        const auto *const bytes{static_cast<const std::byte *>(start)};
        std::vector<std::byte> value{bytes, bytes + type->size};
        write_fields(part.owner(), *type, value.data(), saved.fields, entities);
        world.add(entity, component, value.data());
    }
}

// --- Building ---

// The root, and each part after the one it is attached to.
auto parts_in_order(const Actor &actor) -> std::vector<const Part *>
{
    std::vector<const Part *> parts{actor.root()};
    for (size_t i{0}; i < parts.size(); ++i)
    {
        const std::span<Part *const> children{parts[i]->children()};
        parts.insert(parts.end(), children.begin(), children.end());
    }
    return parts;
}

auto part_named(const Actor &actor, const std::string_view name) -> Part *
{
    const auto found{std::ranges::find(actor.parts(), name, [](const Part *const part) { return part->name(); })};
    return found != actor.parts().end() ? *found : nullptr;
}

auto entities_of(const std::span<const Part *const> parts) -> std::vector<game_entity::EntityId>
{
    std::vector<game_entity::EntityId> entities;
    std::ranges::transform(
        parts,
        std::back_inserter(entities),
        [](const Part *const part) { return part != nullptr ? part->entity().get_id() : no_entity; });
    return entities;
}

// The actor's part for the record's, which it may have already.
auto make_part(Actor &actor, const PartRecord &saved, Part *const parent) -> Part *
{
    if (Part *const existing{part_named(actor, saved.name)})
    {
        if (existing->class_name() != saved.class_name)
        {
            actor.log_warning(
                "its class makes the part {} as {} now, not as {}",
                saved.name,
                existing->class_name(),
                saved.class_name);
        }
        if (!existing->is_root())
        {
            Part *const attached_to{parent != nullptr ? parent : actor.root()};
            if (existing->parent() != attached_to && attached_to != nullptr)
            {
                static_cast<void>(existing->attach_to(*attached_to, transform::KeepWorld::no));
            }
            existing->set_local_position(saved.local.position);
            existing->set_local_rotation(saved.local.rotation);
            existing->set_local_scale(saved.local.scale);
        }
        return existing;
    }
    if (saved.is_default)
    {
        actor.log_warning("its class doesn't make the part {} any more, so the prefab does", saved.name);
    }
    const reflect::TypeInfo *const type{reflect::find_type(saved.class_name)};
    if (type == nullptr || type->add_part == nullptr)
    {
        actor.log_warning("the part {} is a plain one: the game has no part class {}", saved.name, saved.class_name);
        return actor.add_part(saved.name, saved.local, parent);
    }
    return actor.add_part_by_type(*type, saved.name, saved.local, parent);
}

// The actor's behavior for one of a list: for the second Blink there, its second Blink. Null when it has none.
auto behavior_for(const Actor &actor, const std::span<const BehaviorRecord> list, const size_t index) -> Behavior *
{
    const std::string_view class_name{list[index].class_name};
    auto before{std::ranges::count(list.first(index), class_name, &BehaviorRecord::class_name)};
    for (Behavior *const behavior : actor.behaviors())
    {
        if (behavior->class_name() == class_name && before-- == 0)
        {
            return behavior;
        }
    }
    return nullptr;
}

auto make_behaviors(Actor &actor, const std::span<const BehaviorRecord> behaviors) -> void
{
    for (size_t i{0}; i < behaviors.size(); ++i)
    {
        if (behavior_for(actor, behaviors, i) != nullptr)
        {
            continue;
        }
        const reflect::TypeInfo *const type{reflect::find_type(behaviors[i].class_name)};
        if (type == nullptr || type->add_behavior == nullptr)
        {
            actor.log_warning("it goes without a behavior: the game has no class {}", behaviors[i].class_name);
            continue;
        }
        actor.add_behavior_by_type(*type);
    }
}

auto write_actor_fields(
    Actor &actor,
    const std::string_view class_name,
    const std::vector<FieldValue> &fields,
    const part_entities entities) -> void
{
    // A class that is gone was reported, and its fields went with it.
    if (const reflect::TypeInfo *const type{reflect::find_type(class_name)}; actor.class_name() == class_name && type)
    {
        write_fields(actor, *type, &actor, fields, entities);
    }
}

auto write_behavior_fields(
    const Actor &actor,
    Behavior &behavior,
    const BehaviorRecord &saved,
    const part_entities entities) -> void
{
    if (const reflect::TypeInfo *const type{reflect::find_type(saved.class_name)})
    {
        write_fields(actor, *type, &behavior, saved.fields, entities);
    }
}

auto build(Actor &actor, const ActorRecord &record, const Overrides &overrides) -> void
{
    std::vector<Part *> parts;
    parts.reserve(record.parts.size());
    for (const PartRecord &saved : record.parts)
    {
        parts.push_back(make_part(actor, saved, saved.parent < parts.size() ? parts[saved.parent] : nullptr));
    }
    make_behaviors(actor, record.behaviors);

    // The values come when every part is there to be referred to.
    const std::vector<game_entity::EntityId> entities{entities_of(parts)};
    write_actor_fields(actor, record.class_name, record.fields, entities);
    for (size_t i{0}; i < parts.size(); ++i)
    {
        if (Part *const part{parts[i]})
        {
            const PartRecord &saved{record.parts[i]};
            const reflect::TypeInfo *const type{reflect::find_type(saved.class_name)};
            if (type != nullptr && part->class_name() == saved.class_name)
            {
                write_fields(actor, *type, part, saved.fields, entities);
            }
            write_components(*part, saved.components, entities);
        }
    }
    for (size_t i{0}; i < record.behaviors.size(); ++i)
    {
        if (Behavior *const behavior{behavior_for(actor, record.behaviors, i)})
        {
            write_behavior_fields(actor, *behavior, record.behaviors[i], entities);
        }
    }

    write_actor_fields(actor, record.class_name, overrides.fields, entities);
    for (size_t i{0}; i < overrides.behaviors.size(); ++i)
    {
        if (Behavior *const behavior{behavior_for(actor, overrides.behaviors, i)})
        {
            write_behavior_fields(actor, *behavior, overrides.behaviors[i], entities);
        }
        else
        {
            actor.log_warning(
                "it has values of its own for a behavior {} that its prefab doesn't have",
                overrides.behaviors[i].class_name);
        }
    }
}

auto prefabs() -> std::unordered_map<u64, Prefab> &
{
    static std::unordered_map<u64, Prefab> instance;
    return instance;
}

}

auto capture(const Actor &actor) -> ActorRecord
{
    const std::vector<const Part *> parts{parts_in_order(actor)};
    const std::vector<game_entity::EntityId> entities{entities_of(parts)};
    ActorRecord record{
        .class_name = std::string{actor.class_name()},
        .fields = read_fields(reflect::find_type(actor.class_name()), &actor, entities)};
    for (const Part *const part : parts)
    {
        PartRecord saved{
            .name = std::string{part->name()},
            .class_name = std::string{part->class_name()},
            .is_default = part->is_default(),
            .fields = read_fields(reflect::find_type(part->class_name()), part, entities),
            .components = read_components(*part, entities)};
        if (!part->is_root())
        {
            saved.parent = static_cast<u32>(std::ranges::find(parts, part->parent()) - parts.begin());
            saved.local = {
                .position = part->local_position(), .rotation = part->local_rotation(), .scale = part->local_scale()};
        }
        record.parts.push_back(std::move(saved));
    }
    for (const Behavior *const behavior : actor.behaviors())
    {
        record.behaviors.push_back(
            {.class_name = std::string{behavior->class_name()},
             .fields = read_fields(reflect::find_type(behavior->class_name()), behavior, entities)});
    }
    return record;
}

auto spawn(std::shared_ptr<const ActorRecord> record, const SpawnInfo &info, Overrides overrides) -> ActorRef<Actor>
{
    assert(record != nullptr);
    const reflect::TypeInfo *type{reflect::find_type(record->class_name)};
    if (type == nullptr || type->spawn_actor == nullptr)
    {
        log::warning(
            log::Category::script,
            "\"{}\" is a plain actor: the game has no actor class {}",
            info.name,
            record->class_name);
        type = reflect::find_type("actor::Actor");
    }
    detail::BuildStep step{[shared = std::move(record), changes = std::move(overrides)](Actor &actor)
                           { build(actor, *shared, changes); }};
    return ActorRef<Actor>{ActorId{type->spawn_actor(info, &step)}};
}

auto add(const std::string_view name, ActorRecord record) -> void
{
    assert(!name.empty());
    prefabs().insert_or_assign(
        PrefabRef{name}.name_hash(),
        Prefab{.name = std::string{name}, .record = std::make_shared<const ActorRecord>(std::move(record))});
}

auto remove(const std::string_view name) -> void
{
    prefabs().erase(PrefabRef{name}.name_hash());
}

auto clear() -> void
{
    prefabs().clear();
}

auto find(const PrefabRef prefab) -> const Prefab *
{
    const auto found{prefabs().find(prefab.name_hash())};
    return found != prefabs().end() ? &found->second : nullptr;
}

auto all() -> std::vector<const Prefab *>
{
    std::vector<const Prefab *> found;
    std::ranges::transform(prefabs(), std::back_inserter(found), [](const auto &entry) { return &entry.second; });
    std::ranges::sort(found, {}, &Prefab::name);
    return found;
}

}

auto spawn_prefab(const PrefabRef prefab, const SpawnInfo &info) -> ActorRef<Actor>
{
    const prefab::Prefab *const found{prefab::find(prefab)};
    if (found == nullptr)
    {
        log::error(
            log::Category::script,
            "\"{}\" isn't spawned: no prefab is loaded with the name hash {}",
            info.name,
            prefab.name_hash());
        return {};
    }
    return prefab::spawn(
        found->record, {.name = info.name.empty() ? found->name : info.name, .transform = info.transform});
}

}
