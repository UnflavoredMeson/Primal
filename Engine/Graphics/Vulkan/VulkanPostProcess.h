// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"

namespace primal::graphics::vulkan
{
struct VulkanFrameInfo;
}

// The present path (counterpart of D3D12PostProcess.h): a fullscreen triangle that samples the gpass main buffer
// through the bindless resource heap and writes the swapchain image.
namespace primal::graphics::vulkan::post_process
{

auto initialize() -> bool;
auto shutdown() -> void;
// Rebuilds the pipelines after the engine shaders were reloaded.
auto reload() -> bool;

// The target (a swapchain image view) must be in VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL. Every pixel is written, so
// its previous contents don't matter. target_format selects the pipeline.
auto record(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info, VkImageView target_view, VkFormat target_format)
    -> void;

}
