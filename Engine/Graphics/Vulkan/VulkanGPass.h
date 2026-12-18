// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"
#include "VulkanHelpers.h"
#include "VulkanResources.h"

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
// Before the recording: gathers the surface's render items and allocates their data in the frame's constant buffer.
auto prepare(const VulkanFrameInfo &vulkan_info) -> void;
// The passes' draws.
auto depth_prepass(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info) -> void;
auto render(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info) -> void;

auto add_transitions_for_depth_prepass(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void;
auto add_transitions_for_gpass(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void;
auto add_transitions_for_post_process(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void;

// The buffer the position-only meshes' element buffer is bound to: a descriptor can't be empty.
[[nodiscard]] auto zero_buffer() -> const vkx::BufferRange &;

}
