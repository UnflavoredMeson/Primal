// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "Scene.h"

#include <map>
#include <set>
#include <span>
#include <string_view>
#include <vector>

// Instances: actors of a scene that follow a prefab.
//
// An instance has its own name, position, enabled state and attachment, the fields that were set on it and on its
// behaviors, and its root's rotation and scale once they were set. Those are its overrides, so nothing has to be
// compared to find them. Everything else is
// copied from the prefab: the class, the parts and which behaviors there are. The copy is made again when the prefab
// changes, and the scene's file doesn't have it.
//
// The parts' GUIDs are computed from the instance's and the prefab part's, so they are the same every time, and
// references to a part survive a change of the prefab.
namespace primal::editor::model
{

// Files refer to these: the computation can't change.
[[nodiscard]] auto instance_part_guid(const Guid &instance, const Guid &prefab_part) -> Guid;
// Whether the GUID is one that a part of this instance has, had or would have. It needs no prefab.
[[nodiscard]] auto is_instance_part(const Guid &instance, const Guid &part) -> bool;

// Null when there is none.
[[nodiscard]] auto find_prefab(std::span<const Prefab> prefabs, const Guid &guid) -> const Prefab *;
// Whether the actor is an instance whose prefab couldn't be loaded. It has no class and only a plain root, and it is
// saved as it was.
[[nodiscard]] auto is_prefab_missing(const Actor &actor) -> bool;

// The one whose missing prefab has this part, or null. The part can't be seen, but it is there again with the prefab.
[[nodiscard]] auto owner_of_missing_part(std::span<const Actor> actors, const Guid &part) -> const Actor *;
// The parts of an instance with a missing prefab that others in the scene hang on or refer to.
[[nodiscard]] auto missing_parts(const Scene &scene, const Actor &instance) -> std::set<Guid>;

// An instance without overrides, where the prefab's root is.
[[nodiscard]] auto make_instance(const Prefab &prefab) -> Actor;
// Copies the prefab into its instance again. Overrides of a behavior stay with it by its class and order: those of the
// second Blink go to the second Blink. They are dropped, with a warning, when the prefab doesn't have it any more:
// false then.
auto fill_instance(const Prefab &prefab, Actor &instance) -> bool;
// Sets the root's transform. Of an instance, a rotation or scale that is another one is its own from then on.
auto set_root_transform(Actor &actor, const Transform &transform) -> void;
// The same for a transform that was computed to keep the actor in its place, from the one it had: rounding makes
// nothing its own.
auto keep_root_in_place(Actor &actor, const Transform &before, const Transform &computed) -> void;

// Fills every instance in the scene. What hung on a part that is gone hangs on nothing then, and references to it
// become empty. False when something was lost like that, so the scene's file isn't right any more. `file` is for the
// warnings.
auto update_instances(Scene &scene, std::span<const Prefab> prefabs, std::string_view file) -> bool;

// What the instance's fields have where they aren't set, or those of one of its behaviors. The class's default is left
// for fields that aren't here.
[[nodiscard]] auto inherited_fields(const Prefab &prefab, const Actor &instance) -> std::vector<Field>;
[[nodiscard]] auto inherited_fields(const Prefab &prefab, const Actor &instance, u32 behavior) -> std::vector<Field>;

// Replaces GUIDs in the values of all fields, also of classes that aren't known. An empty new GUID empties the value.
auto replace_guids(Actor &actor, const std::map<Guid, Guid> &guids) -> void;

}
