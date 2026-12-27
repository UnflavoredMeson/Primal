// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "AssetFile.h"
#include "EngineAPI/Reflection.h"
#include "Guid.h"
#include "Scene.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the details panel asks about the fields of a class.
namespace primal::editor::model
{

// Its fields after those it inherits. Empty when the registry doesn't know the class.
[[nodiscard]] auto class_fields(std::string_view class_name) -> std::vector<const reflect::FieldInfo *>;
// Whether the field is an id that content gets while the engine runs. A scene stores assets for those, see AssetField.
[[nodiscard]] auto is_content_id(std::string_view component, std::string_view field) -> bool;
// What kind of asset the user can choose for a content id. Nothing for the others.
[[nodiscard]] auto asset_kind_of(std::string_view component, std::string_view field) -> std::optional<AssetKind>;
// Whether a value of the field is a color, which its name says. `type` is the field's type, or its elements' type.
[[nodiscard]] auto is_color(const reflect::FieldInfo &field, reflect::FieldType type) -> bool;
// The value of the field in the list, or null.
[[nodiscard]] auto find_value(const std::vector<Field> &fields, std::string_view name) -> const std::string *;
// The value of a new element of an array or a list, as JSON text.
[[nodiscard]] auto new_element(const reflect::FieldInfo &field) -> std::string;

// `type` is the field's type, or its elements' type.
[[nodiscard]] auto can_refer_to(
    const Scene &scene,
    const reflect::FieldInfo &field,
    reflect::FieldType type,
    const Guid &guid) -> bool;
struct ReferenceTarget
{
    Guid guid{};
    std::string name; // "Crane", or "Crane / Arm" for a part
};
// Everything in the scene that the field can refer to.
[[nodiscard]] auto reference_targets(const Scene &scene, const reflect::FieldInfo &field, reflect::FieldType type)
    -> std::vector<ReferenceTarget>;

// "field_of_view" is shown as "Field of view".
[[nodiscard]] auto field_label(std::string_view name) -> std::string;

}
