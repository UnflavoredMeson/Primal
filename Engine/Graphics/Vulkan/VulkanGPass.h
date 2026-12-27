// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"
#include "VulkanContent.h"
#include "VulkanHelpers.h"
#include "VulkanResources.h"

#include <span>

namespace primal::graphics::vulkan
{
struct VulkanFrameInfo;
}

// The geometry pass (the counterpart of D3D12GPass.h): the depth prepass with a position-only vertex shader, then
// the gpass, into the surface's HDR main buffer. Direct draws only, reversed Z.
namespace primal::graphics::vulkan::gpass
{

constexpr VkFormat main_buffer_format{VK_FORMAT_R16G16B16A16_SFLOAT}; // DXGI_FORMAT_R16G16B16A16_FLOAT
constexpr VkFormat depth_buffer_format{VK_FORMAT_D32_SFLOAT};         // DXGI_FORMAT_D32_FLOAT

auto initialize() -> bool;
auto shutdown() -> void;

// Makes the surface's gpass (its render targets and its frame data) on the rendering thread.
auto add_surface(SurfaceId surface_id) -> void;
// Releases the surface's render targets and its frame data (core::remove_surface()).
auto remove_surface(SurfaceId surface_id) -> void;

// The render targets of the frame's surface.
[[nodiscard]] auto main_buffer(const VulkanFrameInfo &vulkan_info) -> const VulkanRenderTexture &;
[[nodiscard]] auto depth_buffer(const VulkanFrameInfo &vulkan_info) -> const VulkanDepthBuffer &;

// Makes the surface's render targets at least as large as the surface. Call it every frame before rendering anything
// in gpass.
auto set_size(const VulkanFrameInfo &vulkan_info) -> void;
// The content gather: the surface's render items and their data (the items, the views and the materials), in jobs.
// Returns the constant buffer bytes the surface's items need.
auto collect_render_items(const FrameInfo &info, SurfaceId surface_id) -> u64;
// The allocation half: the surface's items' place in the frame's constant buffer. The gather filled the cache.
auto prepare_render_frame(const VulkanFrameInfo &vulkan_info) -> void;
// The number of render items the surface's frame gathered (the scene's items, after the LOD expansion).
[[nodiscard]] auto item_count(const VulkanFrameInfo &vulkan_info) -> u32;
// What a pass of its own draws the surface's items with, after prepare_render_frame(): the same index is the same item.
struct DrawItems
{
    std::span<const id::id_type> entity_ids;
    std::span<const vkx::BufferRange> position_buffers;
    std::span<const content::submesh::IndexBufferView> index_buffers;
    std::span<const VkPrimitiveTopology> primitive_topologies;
    std::span<const vkx::BufferRange> per_object_data;
};
[[nodiscard]] auto draw_items(const VulkanFrameInfo &vulkan_info) -> DrawItems;
// The number of jobs the surface's frame takes: the data's jobs (the objects' data and the materials' data) and the
// recording's batches. The plan is made after the preparation, because the batches depend on the item count.
auto plan_jobs(const VulkanFrameInfo &vulkan_info) -> u32;
// One job of the surface's frame: the objects' data, the materials' data, or a recording batch.
auto run_job(const VulkanFrameInfo &vulkan_info, u32 job) -> void;
// The passes' draws.
auto depth_prepass(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info) -> void;
auto render(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info) -> void;

auto add_transitions_for_depth_prepass(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void;
auto add_transitions_for_gpass(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void;
auto add_transitions_for_post_process(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void;

// The buffer the position-only meshes' element buffer is bound to: a descriptor can't be empty.
[[nodiscard]] auto zero_buffer() -> const vkx::BufferRange &;

}
