// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "D3D12CommonHeaders.h"
#include "D3D12Helpers.h"
#include "D3D12Resources.h"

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
auto prepare(const D3D12FrameInfo &d3d12_info) -> void;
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
