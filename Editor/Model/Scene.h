// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "Utilities/MathTypes.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

// A scene as the editor holds it: data that the files keep and the panels change. The running objects are made of it.
// Classes and fields are named, so a scene opens without the game code that has them.
namespace primal::editor::model
{

// A value that was set. A field that isn't here has its class's default.
struct Field
{
    std::string name;
    std::string value; // JSON text, see FieldValues.h

    [[nodiscard]] auto operator==(const Field &) const -> bool = default;
};

// The assets for a component's field that holds content ids. Those are only known while the engine runs.
struct AssetField
{
    std::string name;
    std::vector<Guid> assets;

    [[nodiscard]] auto operator==(const AssetField &) const -> bool = default;
};

struct Component
{
    std::string type;
    std::vector<Field> fields;
    std::vector<AssetField> assets;

    [[nodiscard]] auto operator==(const Component &) const -> bool = default;
};

struct Transform
{
    math::v3 position{};
    math::v3 rotation_degrees{};
    math::v3 scale{.x = 1.f, .y = 1.f, .z = 1.f};

    [[nodiscard]] auto operator==(const Transform &other) const -> bool;
};

struct Part
{
    Guid guid{};
    std::string name;
    std::string class_name;
    Guid parent{}; // a part of the same actor; none for the root
    bool is_enabled{true};
    Transform transform{}; // relative to the parent
    std::vector<Field> fields;
    std::vector<Component> components;

    [[nodiscard]] auto operator==(const Part &) const -> bool = default;
};

struct Behavior
{
    std::string class_name;
    std::vector<Field> fields;

    [[nodiscard]] auto operator==(const Behavior &) const -> bool = default;
};

struct Actor
{
    Guid guid{};
    std::string name;
    std::string class_name;
    Guid prefab{}; // none when it isn't an instance of one
    bool is_enabled{true};
    Guid attached_to{}; // the part of another actor that the root follows, or none
    // Of an instance: whether these of its root were set on it, or follow the prefab. The position is always its own.
    bool has_own_rotation{false};
    bool has_own_scale{false};
    std::vector<Field> fields;
    std::vector<Part> parts; // the first is the root
    std::vector<Behavior> behaviors;

    [[nodiscard]] auto operator==(const Actor &) const -> bool = default;
};

struct Scene
{
    std::string name;
    std::vector<Actor> actors;

    [[nodiscard]] auto operator==(const Scene &) const -> bool = default;
};

// An actor to place in scenes.
struct Prefab
{
    Guid guid{};
    std::string name;
    Actor actor{};

    [[nodiscard]] auto operator==(const Prefab &) const -> bool = default;
};

// Null when it isn't in the scene.
[[nodiscard]] auto find_actor(const Scene &scene, const Guid &guid) -> const Actor *;
// The actor that has the part, or null.
[[nodiscard]] auto owner_of(const Scene &scene, const Guid &part) -> const Actor *;
// Those of the actors that don't hang on another one of them, at any depth: what is done to these takes the rest along.
[[nodiscard]] auto topmost_actors(const Scene &scene, std::span<const Guid> actors) -> std::vector<Guid>;

// What is wrong with how the actors hang together, or nothing: no parts, a missing or repeated GUID, a parent or an
// attachment that isn't there, a loop.
[[nodiscard]] auto find_problem(std::span<const Actor> actors) -> std::string;
// Removes the values of reference fields that name nothing in the scene, with a warning for each.
auto drop_dead_references(std::span<Actor> actors, std::string_view file) -> void;

}
