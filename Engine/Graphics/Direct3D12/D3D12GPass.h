// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "D3D12CommonHeaders.h"
#include "D3D12Helpers.h"
#include "D3D12Resources.h"

#include <span>

namespace primal::graphics::d3d12
{
struct D3D12FrameInfo;
}
namespace primal::graphics::d3d12::gpass
{

constexpr DXGI_FORMAT main_buffer_format{DXGI_FORMAT_R16G16B16A16_FLOAT};
constexpr DXGI_FORMAT depth_buffer_format{DXGI_FORMAT_D32_FLOAT};

struct OpaqueRootParameter
{
    enum Parameter : u32
    {
        global_shader_data,
        per_object_data,
        position_buffer,
        element_buffer,
        material_data,
        directional_lights,
        cullable_lights,
        light_grid,
        light_index_list,

        count
    };
};

auto initialize() -> bool;
auto shutdown() -> void;

// Makes the surface's gpass (its render targets and its frame data) on the rendering thread.
auto add_surface(SurfaceId surface_id) -> void;
// Releases the surface's render targets and its frame data (core::remove_surface()).
auto remove_surface(SurfaceId surface_id) -> void;

// The render targets of the frame's surface.
[[nodiscard]] auto main_buffer(const D3D12FrameInfo &d3d12_info) -> const D3D12RenderTexture &;
[[nodiscard]] auto depth_buffer(const D3D12FrameInfo &d3d12_info) -> const D3D12DepthBuffer &;

// Makes the surface's render targets at least as large as the surface. Call it every frame before rendering anything
// in gpass.
auto set_size(const D3D12FrameInfo &d3d12_info) -> void;
// Before the recording: gathers the surface's render items and allocates their data in the frame's constant buffer.
// The content gather: the surface's render items and their data (the items, the views and the materials), in jobs.
// Returns the constant buffer bytes the surface's items need.
auto collect_render_items(const FrameInfo &info, SurfaceId surface_id) -> u64;
// The allocation half: the surface's items' place in the frame's constant buffer. The gather filled the cache.
auto prepare_render_frame(const D3D12FrameInfo &d3d12_info) -> void;
// The number of render items the surface's frame gathered (the scene's items, after the LOD expansion).
[[nodiscard]] auto item_count(const D3D12FrameInfo &d3d12_info) -> u32;
// What a pass of its own draws the surface's items with, after prepare_render_frame(): the same index is the same item.
struct DrawItems
{
    std::span<const id::id_type> entity_ids;
    std::span<const D3D12_GPU_VIRTUAL_ADDRESS> position_buffers;
    std::span<const D3D12_INDEX_BUFFER_VIEW> index_buffer_views;
    std::span<const D3D_PRIMITIVE_TOPOLOGY> primitive_topologies;
    std::span<const D3D12_GPU_VIRTUAL_ADDRESS> per_object_data;
};
[[nodiscard]] auto draw_items(const D3D12FrameInfo &d3d12_info) -> DrawItems;
// The number of jobs the surface's frame takes: the data's jobs (the objects' data and the materials' data) and the
// recording's batches. The plan is made after the preparation, because the batches depend on the item count.
auto plan_jobs(const D3D12FrameInfo &d3d12_info) -> u32;
// One job of the surface's frame: the objects' data, the materials' data, or a recording batch.
auto run_job(const D3D12FrameInfo &d3d12_info, u32 job) -> void;
// The passes' draws.
auto depth_prepass(id3d12_graphics_command_list *cmd_list, const D3D12FrameInfo &d3d12_info) -> void;
auto render(id3d12_graphics_command_list *cmd_list, const D3D12FrameInfo &d3d12_info) -> void;

auto add_transitions_for_depth_prepass(d3dx::D3D12ResourceBarrier &barriers, const D3D12FrameInfo &d3d12_info) -> void;
auto add_transitions_for_gpass(d3dx::D3D12ResourceBarrier &barriers, const D3D12FrameInfo &d3d12_info) -> void;
auto add_transitions_for_post_process(d3dx::D3D12ResourceBarrier &barriers, const D3D12FrameInfo &d3d12_info) -> void;

auto set_render_targets_for_depth_prepass(id3d12_graphics_command_list *cmd_list, const D3D12FrameInfo &d3d12_info)
    -> void;
auto set_render_targets_for_gpass(id3d12_graphics_command_list *cmd_list, const D3D12FrameInfo &d3d12_info) -> void;
}
