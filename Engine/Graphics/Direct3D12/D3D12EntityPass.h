// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"

namespace primal::graphics::d3d12
{
struct D3D12FrameInfo;
}

// Draws a surface's meshes with their entity's id in place of a color (the counterpart of VulkanEntityPass.h): into one
// pixel for a pick, and the outlined ones into a texture of the surface's size, around which the outline goes.
namespace primal::graphics::d3d12::entity_pass
{

auto initialize() -> bool;
auto shutdown() -> void;
// Rebuilds the pipelines after the engine shaders were reloaded.
auto recreate_pipelines() -> bool;

auto request_pick(SurfaceId surface_id, u32 x, u32 y, pick_callback callback) -> void;
// Drops the surface's picks without calling them, and its texture. The GPU must be done with them.
auto remove_surface(SurfaceId surface_id) -> void;
// Takes the picks that the frame of frame_index drew (its fence passed); call_finished_picks() calls them.
auto collect_finished_picks(u32 frame_index) -> void;
// After the frame's submit: a callback may ask for another pick, or remove or resize surfaces.
auto call_finished_picks() -> void;

// Before the recording: makes the surface's texture large enough for its outline.
auto prepare(const D3D12FrameInfo &info, const Outline &outline) -> void;
// Both after the gpass's prepare_render_frame() and jobs. They change the viewport, the scissor rectangle and the
// render targets.
auto record_picks(id3d12_graphics_command_list *cmd_list, const D3D12FrameInfo &info) -> void;
// The target must be a render target; its contents are kept.
auto record_outline(
    id3d12_graphics_command_list *cmd_list,
    const D3D12FrameInfo &info,
    const Outline &outline,
    D3D12_CPU_DESCRIPTOR_HANDLE target_rtv) -> void;

}
