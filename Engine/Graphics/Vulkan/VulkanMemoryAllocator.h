// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"

namespace primal::graphics::vulkan::memory
{

// Creates the memory allocator for the device. The allocator lives in this module, so the Vulkan memory headers stay
// out of the rest of the engine.
auto create_allocator(VkInstance instance, VkPhysicalDevice physical_device, VkDevice device) -> bool;
auto destroy_allocator() -> void;
}
