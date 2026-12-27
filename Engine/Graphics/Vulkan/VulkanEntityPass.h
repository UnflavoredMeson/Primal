// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"

namespace primal::graphics::vulkan
{
struct VulkanFrameInfo;
}

// Draws a surface's meshes with their entity's id in place of a color (the counterpart of D3D12EntityPass.h): into one
// pixel for a pick, and the outlined ones into a texture of the surface's size, around which the outline goes.
namespace primal::graphics::vulkan::entity_pass
{

auto initialize() -> bool;
auto shutdown() -> void;
// Rebuilds the pipelines after the engine shaders were reloaded.
auto reload() -> bool;

auto request_pick(SurfaceId surface_id, u32 x, u32 y, pick_callback callback) -> void;
// Drops the surface's picks without calling them, and its texture. The GPU must be done with them.
auto remove_surface(SurfaceId surface_id) -> void;
// Takes the picks that the frame of frame_index drew (its fence passed); call_finished_picks() calls them.
auto collect_finished_picks(u32 frame_index) -> void;
// After the frame's submit: a callback may ask for another pick, or remove or resize surfaces.
auto call_finished_picks() -> void;

// Before the recording: makes the surface's texture large enough for its outline.
auto prepare(const VulkanFrameInfo &info, const Outline &outline) -> void;
// Both after the gpass's prepare_render_frame() and jobs, outside of a rendering scope. They set their own viewport.
auto record_picks(VkCommandBuffer cmd, const VulkanFrameInfo &info) -> void;
// The target must be in VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; its contents are kept.
auto record_outline(
    VkCommandBuffer cmd,
    const VulkanFrameInfo &info,
    const Outline &outline,
    VkImageView target_view,
    VkFormat target_format) -> void;

}
