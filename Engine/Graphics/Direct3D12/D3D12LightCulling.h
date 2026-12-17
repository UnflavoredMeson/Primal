// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"
#include "D3D12Helpers.h"

namespace primal::graphics::d3d12
{
struct D3D12FrameInfo;
}

namespace primal::graphics::d3d12::delight
{

auto initialize() -> bool;
auto shutdown() -> void;
auto recreate_pipelines() -> bool;

[[nodiscard]] auto add_culler() -> id::id_type;
auto remove_culler(id::id_type id) -> void;

// Before recording: makes the surface's culling buffers fit its size and field of view (they may be recreated here, so
// recording, which binds them, can run in parallel afterwards).
auto prepare(const D3D12FrameInfo &d3d12_info) -> void;
// Records the culling dispatches (and the grid frustums after prepare() resized).
auto cull_lights(
    id3d12_graphics_command_list *cmd_list,
    const D3D12FrameInfo &d3d12_info,
    d3dx::D3D12ResourceBarrier &barriers) -> void;

// The light grid and the light index list the gpass's pixel shaders read.
auto light_grid_opaque(id::id_type light_culling_id, u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS;
auto light_index_list_opaque(id::id_type light_culling_id, u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS;
}
