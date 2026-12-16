// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

namespace primal::graphics
{

// The CPU can record up to this many frames ahead of the GPU. Per-frame resources (constant buffers, light buffers,
// command allocators/pools, deferred releases) have this many copies, in both backends.
inline constexpr u32 frame_buffer_count{3};

}
