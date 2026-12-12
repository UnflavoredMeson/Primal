// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Geometry.h"

#include <vector>

namespace primal::tools
{

[[nodiscard]] auto pack_geometry_for_engine(const LodGroup &lod_group) -> std::vector<u8>;

}
