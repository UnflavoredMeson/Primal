// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Content/ContentToEngine.h"
#include "EnginePacking.h"
#include "Geometry.h"
#include "PrimitiveMesh.h"

#include <doctest.h>

#include <vector>

// Meshes from the content tools, in the formats that the editor's own material draws.
namespace graphics_test
{

// A cube with flat faces around the origin, as the data of a mesh asset.
[[nodiscard]] inline auto packed_cube(const f32 width = 1.f) -> std::vector<u8>
{
    // The size is the distance from the center to a face.
    const f32 half{width * 0.5f};
    auto scene{primal::tools::create_primitive_mesh(
        {.type = primal::tools::PrimitiveMeshType::cube, .size = {.x = half, .y = half, .z = half}})};
    REQUIRE(scene.has_value());
    primal::tools::process_scene(*scene, {.calculate_normals = 1, .calculate_tangents = 1}, nullptr);
    return primal::tools::pack_geometry_for_engine(scene->lod_groups[0]);
}

// A meter wide, for the renderer. The caller destroys it.
[[nodiscard]] inline auto create_cube() -> primal::id::id_type
{
    const std::vector<u8> data{packed_cube()};
    const primal::id::id_type cube{primal::content::create_resource(data.data(), primal::content::AssetType::mesh)};
    REQUIRE(primal::id::is_valid(cube));
    return cube;
}

}
