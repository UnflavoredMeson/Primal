// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Geometry.h"

#include <vector>

namespace primal::tools
{

struct TextureData;

[[nodiscard]] auto pack_geometry_for_engine(const LodGroup &lod_group) -> std::vector<u8>;
[[nodiscard]] auto pack_texture_for_engine(const TextureData &data) -> std::vector<u8>;

}
