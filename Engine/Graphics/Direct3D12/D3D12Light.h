// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"
#include "Graphics/Lights.h"

namespace primal::graphics::d3d12
{
struct D3D12FrameInfo;
}

namespace primal::graphics::d3d12::light
{

auto initialize() -> bool;
auto shutdown() -> void;

auto update_light_buffers(const D3D12FrameInfo &d3d12_info) -> void;
auto non_cullable_light_buffer(u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS;
auto cullable_light_buffer(u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS;
auto culling_info_buffer(u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS;
auto bounding_spheres_buffer(u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS;

using graphics::light::ambient_light;
using graphics::light::cullable_light_count;
using graphics::light::non_cullable_light_count;
}
