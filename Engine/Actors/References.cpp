// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "References.h"

#include "../EngineAPI/Actor.h"

#include <cstring>

namespace primal::actor
{
namespace
{

// Every ActorRef<T> holds the same as an ActorRef<Actor>, and the class is checked when it is written.
template <class Reference>
auto load(const void *const value) -> Reference
{
    Reference reference{};
    std::memcpy(&reference, value, sizeof(reference));
    return reference;
}

template <class Reference>
auto store(const Reference reference, void *const value) -> void
{
    std::memcpy(value, &reference, sizeof(reference));
}

auto reference_type(const reflect::FieldInfo &field) -> reflect::FieldType
{
    const bool has_elements{field.type == reflect::FieldType::array || field.type == reflect::FieldType::list};
    return has_elements ? field.element_type : field.type;
}

}

auto reference_entity(const reflect::FieldInfo &field, const void *const value) -> game_entity::EntityId
{
    const Part *part{nullptr};
    if (reference_type(field) == reflect::FieldType::actor_ref)
    {
        const Actor *const actor{load<ActorRef<Actor>>(value).get()};
        part = actor != nullptr ? actor->root() : nullptr;
    }
    else if (reference_type(field) == reflect::FieldType::part_ref)
    {
        part = load<PartRef<Part>>(value).get();
    }
    return part != nullptr ? part->entity().get_id() : game_entity::EntityId{id::invalid_id};
}

auto set_reference(const reflect::FieldInfo &field, void *const value, const game_entity::EntityId entity)
    -> std::expected<void, ReferenceError>
{
    const reflect::FieldType type{reference_type(field)};
    if (type != reflect::FieldType::actor_ref && type != reflect::FieldType::part_ref)
    {
        return std::unexpected{ReferenceError::not_a_reference};
    }
    const Actor *const actor{id::is_valid(entity) ? owner_of(entity) : nullptr};
    const Part *const part{actor != nullptr ? actor->part_of(entity) : nullptr};
    if (id::is_valid(entity) && part == nullptr)
    {
        return std::unexpected{ReferenceError::no_object};
    }
    if (type == reflect::FieldType::actor_ref)
    {
        if (actor != nullptr && !actor->is_a(field.referenced_class))
        {
            return std::unexpected{ReferenceError::wrong_class};
        }
        store(ActorRef<Actor>{actor}, value);
        return {};
    }
    if (part != nullptr && !part->is_a(field.referenced_class))
    {
        return std::unexpected{ReferenceError::wrong_class};
    }
    store(PartRef<Part>{part}, value);
    return {};
}

}
