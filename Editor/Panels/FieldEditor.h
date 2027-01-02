// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/Scene.h"

#include <span>
#include <string_view>
#include <vector>

// Rows of a property grid for the fields of any reflected class, without code for the class.
namespace primal::editor::panels
{

// One object with fields.
struct FieldSource
{
    model::FieldOwner owner{};
    std::vector<model::Field> stored;   // the values that were set
    std::vector<model::Field> defaults; // what the others are
    std::vector<model::AssetField> assets;
    bool is_from_prefab{false}; // its assets aren't marked as set
};

// The fields of one object, or of several of the same class: an edit goes to all of them, and a value that differs is
// mixed. Editing that starts from the last one's. Call it in a property grid.
auto draw_field_rows(model::EditorState &state, std::string_view class_name, std::span<const FieldSource> sources)
    -> void;

}
