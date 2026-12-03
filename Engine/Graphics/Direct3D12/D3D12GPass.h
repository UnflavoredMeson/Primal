// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "D3D12CommonHeaders.h"
#include "D3D12Helpers.h"
#include "D3D12Resources.h"

namespace primal::graphics::d3d12
{
struct d3d12_frame_info;
}
namespace primal::graphics::d3d12::gpass
{

constexpr DXGI_FORMAT main_buffer_format{DXGI_FORMAT_R16G16B16A16_FLOAT};
constexpr DXGI_FORMAT depth_buffer_format{DXGI_FORMAT_D32_FLOAT};

struct opaque_root_parameter
{
    enum parameter : u32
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

struct draw_indexed_indirect_command
{
    union
    {
        struct
        {
            D3D12_GPU_VIRTUAL_ADDRESS parameters[opaque_root_parameter::count];
        } opaque;
    };

    D3D12_INDEX_BUFFER_VIEW index_buffer_view;
    D3D12_DRAW_INDEXED_ARGUMENTS draw_indexed_args;
};

auto initialize() -> bool;
auto shutdown() -> void;

[[nodiscard]] auto main_buffer() -> const d3d12_render_texture &;
[[nodiscard]] auto depth_buffer() -> const d3d12_depth_buffer &;

// NOTE: call this every frame before rendering anything in gpass.
auto set_size(const math::u32v2 size) -> void;
auto depth_prepass(id3d12_graphics_command_list *const cmd_list, const d3d12_frame_info &d3d12_info) -> void;
auto render(id3d12_graphics_command_list *const cmd_list, const d3d12_frame_info &d3d12_info) -> void;
auto depth_prepass_indirect(id3d12_graphics_command_list *const cmd_list, const d3d12_frame_info &d3d12_info) -> void;
auto render_indirect(id3d12_graphics_command_list *const cmd_list, const d3d12_frame_info &d3d12_info) -> void;

auto add_transitions_for_depth_prepass(d3dx::d3d12_resource_barrier &barriers) -> void;
auto add_transitions_for_gpass(d3dx::d3d12_resource_barrier &barriers) -> void;
auto add_transitions_for_post_process(d3dx::d3d12_resource_barrier &barriers) -> void;

auto set_render_targets_for_depth_prepass(id3d12_graphics_command_list *const cmd_list) -> void;
auto set_render_targets_for_gpass(id3d12_graphics_command_list *const cmd_list) -> void;
}
