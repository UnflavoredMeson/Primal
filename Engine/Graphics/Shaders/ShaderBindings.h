// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

namespace primal::graphics::shader_bindings
{

inline constexpr u32 register_class_stride{100};
inline constexpr u32 cbv_binding_shift{0 * register_class_stride};
inline constexpr u32 srv_binding_shift{1 * register_class_stride};
inline constexpr u32 uav_binding_shift{2 * register_class_stride};
inline constexpr u32 sampler_binding_shift{3 * register_class_stride};
inline constexpr u32 register_space{0};
inline constexpr u32 root_descriptor_set{0};
inline constexpr u32 resource_heap_set{1};
inline constexpr u32 resource_heap_binding{2};
inline constexpr u32 sampler_heap_set{1};
inline constexpr u32 sampler_heap_binding{0};

}
