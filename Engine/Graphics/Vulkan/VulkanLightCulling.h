// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Port of Direct3D12/D3D12LightCulling.h (Copyright (c) Arash Khatami): the Vulkan counterpart of the tiled light
// culling.
#pragma once
#include "VulkanCommonHeaders.h"
#include "VulkanHelpers.h"

namespace primal::graphics::vulkan
{
struct VulkanFrameInfo;
}

// Tiled light culling (counterpart of D3D12LightCulling.h): a compute pass computes the frustum of every screen tile
// (when the view size or the field of view changes), another one culls the cullable lights against those frustums and
// the depth buffer, writing a light grid + light index list that the gpass pixel shaders read.
namespace primal::graphics::vulkan::delight
{

auto initialize() -> bool;
auto shutdown() -> void;
// Makes the compute pipelines again from the current engine shaders (graphics::reload_shaders()).
auto recreate_pipelines() -> bool;

// The cullers: one per surface, because the culling depends on the surface's camera and size.
[[nodiscard]] auto add_culler() -> id::id_type;
auto remove_culler(id::id_type id) -> void;

// Before recording: makes the surface's culling buffers fit its size and field of view (they may be recreated here, so
// recording, which binds them, can run in parallel afterwards).
auto prepare(const VulkanFrameInfo &vulkan_info) -> void;
// Records the culling dispatches (and the grid frustums after prepare() resized). Applies the barriers collected so far
// (the gpass transitions included, like D3D12) and adds the transitions of the light grid / index list for the gpass,
// which the caller applies.
auto cull_lights(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info, vkx::VulkanBarrier &barriers) -> void;

// The light grid and the light index list the gpass's pixel shaders read. Invalid until the culling has run for the
// surface's frame.
[[nodiscard]] auto light_grid_opaque(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange;
[[nodiscard]] auto light_index_list_opaque(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange;

}
