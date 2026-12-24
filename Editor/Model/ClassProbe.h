// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Scene.h"

#include <string>
#include <string_view>
#include <vector>

// What an engine or game class makes, learned by making one: the values its fields start with, and the parts and
// components that its constructor adds. The object is destroyed right after. It never begins play, since the editor
// runs no frames of the game.
namespace primal::editor::model
{

struct ProbedComponent
{
    std::string type;
    std::vector<Field> defaults;
};

struct ProbedPart
{
    std::string name;
    std::string class_name;
    std::string parent_name; // empty for the root
    Transform transform{};   // relative to the parent
    std::vector<ProbedComponent> components;
};

struct ProbedClass
{
    std::vector<Field> defaults;   // of its own fields and of the ones it inherits, which come first
    std::vector<ProbedPart> parts; // an actor class: those of its constructor. A part class: itself.
};

// Null when the registry doesn't know the class or can't make it. Call it between frames. The answer is kept, and the
// pointer is good, until clear_class_cache().
[[nodiscard]] auto probe_class(std::string_view class_name) -> const ProbedClass *;
// Null when it isn't a component that a scene keeps.
[[nodiscard]] auto component_defaults(std::string_view type) -> const std::vector<Field> *;
// Before a game library is unloaded and after one is loaded.
auto clear_class_cache() -> void;

// The classes that can be made by their name, and the components that a scene keeps, without the transform's. Sorted.
[[nodiscard]] auto actor_classes() -> std::vector<std::string>;
[[nodiscard]] auto part_classes() -> std::vector<std::string>;
[[nodiscard]] auto behavior_classes() -> std::vector<std::string>;
[[nodiscard]] auto component_types() -> std::vector<std::string>;

}
