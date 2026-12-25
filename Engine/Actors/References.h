// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../EngineAPI/GameEntity.h"
#include "../EngineAPI/Reflection.h"

#include <expected>

// Reflected ActorRef and PartRef fields as entities: what a file and the editor can name. `value` is the field's value
// or one element of its array or list.
namespace primal::actor
{

enum class ReferenceError : u8
{
    not_a_reference, // the field is something else
    no_object,       // the entity is gone, or it isn't a part's
    wrong_class,
};

// A part's entity, or an actor's root. Invalid when the reference is empty or its object is gone.
[[nodiscard]] PRIMAL_API auto reference_entity(const reflect::FieldInfo &field, const void *value)
    -> game_entity::EntityId;
// Any entity of an actor names it, and an invalid one empties the reference. Nothing changes after an error.
[[nodiscard]] PRIMAL_API auto set_reference(const reflect::FieldInfo &field, void *value, game_entity::EntityId entity)
    -> std::expected<void, ReferenceError>;

}
