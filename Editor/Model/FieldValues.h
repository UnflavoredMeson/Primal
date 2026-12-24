// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "EngineAPI/Reflection.h"

#include <expected>
#include <string>
#include <string_view>

// Values of reflected fields as JSON text, the form in which the model and the files keep them: numbers, true and
// false, vectors as arrays, matrices as four rows, enums by the entry's name. 64-bit integers are strings, since a
// JSON number is a double for most programs and that holds only 53 bits. A reference is the GUID of a part or an
// actor, or an empty string. A prefab is its name, or "#" and the hash of its name when it comes from an object.
namespace primal::editor::model
{

enum class FieldError : u8
{
    not_json,
    wrong_type,
    out_of_range,  // of the type, or of the field's own limits
    unknown_entry, // the enum has none of that name or value
    not_finite,    // JSON has no NaN and no infinity
    is_reference,  // a GUID is no entity until the scene runs
};

[[nodiscard]] auto check_field(const reflect::FieldInfo &field, std::string_view text)
    -> std::expected<void, FieldError>;
// The field's value in the object.
[[nodiscard]] auto field_text(const reflect::FieldInfo &field, const void *object)
    -> std::expected<std::string, FieldError>;
// Sets the field in the object. A refused text changes nothing.
[[nodiscard]] auto set_field(const reflect::FieldInfo &field, std::string_view text, void *object)
    -> std::expected<void, FieldError>;
// Whether it holds references, one or several.
[[nodiscard]] auto is_reference(const reflect::FieldInfo &field) -> bool;

}
