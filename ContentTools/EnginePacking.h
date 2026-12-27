// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Geometry.h"

#include <span>
#include <vector>

namespace primal::tools
{

struct TextureData;

[[nodiscard]] auto pack_geometry_for_engine(const LodGroup &lod_group) -> std::vector<u8>;
// The submeshes of all LODs in a geometry that was packed: a render item needs a material for each. 0 when it is
// broken.
[[nodiscard]] auto packed_submesh_count(std::span<const u8> geometry) -> u32;
[[nodiscard]] auto pack_texture_for_engine(const TextureData &data) -> std::vector<u8>;

}
