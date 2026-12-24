// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/Scene.h"

#include <string_view>
#include <vector>

// Rows of a property grid for the fields of any reflected class, without code for the class.
namespace primal::editor::panels
{

// `stored` are the values that were set, `defaults` those of the class. Call it in a property grid.
auto draw_field_rows(
    model::EditorState &state,
    const model::FieldOwner &owner,
    std::string_view class_name,
    const std::vector<model::Field> &stored,
    const std::vector<model::Field> *defaults) -> void;

}
