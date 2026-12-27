// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Guid.h"

#include <map>

namespace primal::editor::model
{

struct ShownMesh
{
    id::id_type geometry{id::invalid_id}; // invalid while its file is read
    u32 submesh_count{0};                 // of all its LODs

    [[nodiscard]] auto operator==(const ShownMesh &) const -> bool = default;
};
// By the asset. One that is missing or can't be loaded isn't in it.
using shown_meshes = std::map<Guid, ShownMesh>;

}
