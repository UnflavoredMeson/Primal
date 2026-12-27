// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"
#include "../EngineAPI/Actor.h"
#include "../EngineAPI/Reflection.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Prefabs: an actor described as data, and spawned as often as wanted. Game code spawns them with
// actor::spawn_prefab(). Everything here is for the frame thread.
//
// A record is an actor without the actor: its class, its parts, its behaviors and the values of their reflected fields.
// Classes and fields are known by name, so a record outlives changes to the game's classes: what is gone is left out or
// replaced with something plain, with a warning, and never fails the spawn.
//
// The class's constructor runs first. A part of the record that the constructor has made already is found by its name
// and only gets its values, so the class can hold a pointer to it. The same goes for its behaviors, by their class and
// order.
namespace primal::actor::prefab
{

// The value of one field: the bytes of its elements, or of a string's characters. A reference (an ActorRef, a PartRef
// or an entity) is the u32 index of a part in the record, for an ActorRef of any of the actor's. It is u32_invalid_id
// when it is empty or names something outside of the actor.
struct FieldValue
{
    std::string name;
    reflect::FieldType type{};
    reflect::FieldType element_type{};
    u32 count{0};
    std::vector<std::byte> bytes;
};

struct ComponentRecord
{
    std::string type_name;
    std::vector<FieldValue> fields;
};

struct PartRecord
{
    std::string name;
    std::string class_name;
    u32 parent{u32_invalid_id}; // an index before this one, or invalid for the root
    Transform local{};          // not used for the root: SpawnInfo has its transform
    bool is_default{false};     // made by the constructor of the actor's class
    std::vector<FieldValue> fields;
    std::vector<ComponentRecord> components;
};

struct BehaviorRecord
{
    std::string class_name;
    std::vector<FieldValue> fields;
};

struct ActorRecord
{
    std::string class_name;
    std::vector<FieldValue> fields;
    std::vector<PartRecord> parts; // the root first, and each one after its parent
    std::vector<BehaviorRecord> behaviors;
};

// What an instance has different from its prefab. The second Blink here is for the actor's second Blink.
struct Overrides
{
    std::vector<FieldValue> fields;
    std::vector<BehaviorRecord> behaviors;
};

struct Prefab
{
    std::string name;
    std::shared_ptr<const ActorRecord> record;
};

[[nodiscard]] PRIMAL_API auto capture(const Actor &actor) -> ActorRecord;

// Like actor::spawn(): right away between frames, and at the next sync point inside one. The record is shared, so many
// waiting spawns cost little. It must not be null.
PRIMAL_API auto spawn(std::shared_ptr<const ActorRecord> record, const SpawnInfo &info = {}, Overrides overrides = {})
    -> ActorRef<Actor>;

// The prefabs that spawn_prefab() finds. Adding a name again replaces its prefab: actors that exist stay as they are,
// and spawns that wait still get the old one.
PRIMAL_API auto add(std::string_view name, ActorRecord record) -> void;
PRIMAL_API auto remove(std::string_view name) -> void;
PRIMAL_API auto clear() -> void;
// Null when there is none. The pointer is good until that prefab is replaced or removed.
[[nodiscard]] PRIMAL_API auto find(PrefabRef prefab) -> const Prefab *;
// Sorted by name.
[[nodiscard]] PRIMAL_API auto all() -> std::vector<const Prefab *>;

}
