// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanMemoryAllocator.h"

// The Vulkan Memory Allocator is a single-header library: its implementation is compiled here, once, with its own
// warnings silenced. It loads the Vulkan functions through the pointers the engine hands it, so nothing links the
// Vulkan loader.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace primal::graphics::vulkan::memory
{
namespace
{
VmaAllocator allocator{VK_NULL_HANDLE};
}

auto create_allocator(const VkInstance instance, const VkPhysicalDevice physical_device, const VkDevice device) -> bool
{
    // The engine's own loader pointers: VMA fetches the rest of the functions through them.
    const VmaVulkanFunctions functions{
        .vkGetInstanceProcAddr = ::vkGetInstanceProcAddr,
        .vkGetDeviceProcAddr = ::vkGetDeviceProcAddr,
    };

    VmaAllocatorCreateInfo info{};
    info.physicalDevice = physical_device;
    info.device = device;
    info.instance = instance;
    info.pVulkanFunctions = &functions;

    const VkResult result{vmaCreateAllocator(&info, &allocator)};
    if (result != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "The Vulkan memory allocator could not be created");
        return false;
    }
    return true;
}

auto destroy_allocator() -> void
{
    if (allocator != VK_NULL_HANDLE)
    {
        vmaDestroyAllocator(allocator);
        allocator = VK_NULL_HANDLE;
    }
}

}
