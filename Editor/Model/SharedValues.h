// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "EngineAPI/Reflection.h"
#include "JsonFile.h"
#include "Scene.h"

#include <span>
#include <string>
#include <vector>

// What several actors have in common, for the details panel.
namespace primal::editor::model
{

// The values of one field of several objects, as one: what isn't the same in all of them is null. That is an element
// of a vector, a matrix, an array or a list, or else the whole value: a color and lists of different lengths don't mix.
[[nodiscard]] auto shared_value(const reflect::FieldInfo &field, std::span<const json_value> values) -> json_value;
// One object's value after an edit of the shared one: only what the edit changed is another.
[[nodiscard]] auto with_change(json_value value, const json_value &shared_before, const json_value &shared_after)
    -> json_value;

// The components that every actor's root has, in the order of the last actor's.
[[nodiscard]] auto shared_components(std::span<const Actor> actors) -> std::vector<std::string>;
// The behaviors that every actor has, in the order of the last actor's. The second Blink of one goes with the second
// Blink of the others.
struct SharedBehavior
{
    std::string class_name;
    std::vector<u32> indices; // its place in each actor's list
};
[[nodiscard]] auto shared_behaviors(std::span<const Actor> actors) -> std::vector<SharedBehavior>;

// Every component of the part: those of its class, then those that were added.
[[nodiscard]] auto component_types_of(const Actor &actor, const Part &part) -> std::vector<std::string>;

}
