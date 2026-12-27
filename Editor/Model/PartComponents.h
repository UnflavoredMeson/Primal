// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "ClassProbe.h"
#include "ECS/Ecs.h"
#include "EngineAPI/Reflection.h"
#include "Scene.h"

#include <optional>

// The values that a part's components start the scene with: its class's, with the ones the scene sets over them.
namespace primal::editor::model
{

// The part as its class makes it. The actor's class may give its parts other values than their own classes do. Null
// when the classes aren't known.
[[nodiscard]] auto made_part(const Actor &actor, const Part &part) -> const ProbedPart *;
// The same for one of its components: its default values, or null when no class adds it.
[[nodiscard]] auto made_component(const Actor &actor, const Part &part, std::string_view type)
    -> const std::vector<Field> *;

// Writes the values into `component`, one of `type`. False when the part doesn't have one. Fields with content ids keep
// what they have: a scene names assets for those.
[[nodiscard]] auto read_component(const Actor &actor, const Part &part, const reflect::TypeInfo &type, void *component)
    -> bool;

template <ecs::ComponentData T>
[[nodiscard]] auto component_of(const Actor &actor, const Part &part) -> std::optional<T>
{
    const reflect::TypeInfo *const type{ecs::component_type(ecs::component_id<T>())};
    T value{};
    return type != nullptr && read_component(actor, part, *type, &value) ? std::optional{value} : std::nullopt;
}

// The asset that the scene has for a content id, see AssetField. Invalid when it has none.
[[nodiscard]] auto asset_of(const Part &part, std::string_view component, std::string_view field) -> Guid;
// The same for the geometry of its render::MeshRenderer.
[[nodiscard]] auto mesh_of(const Part &part) -> Guid;

// Whether the part and everything it hangs on are enabled.
[[nodiscard]] auto is_enabled_in_scene(const Scene &scene, const Actor &actor, const Part &part) -> bool;

}
