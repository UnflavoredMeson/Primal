// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanMemoryAllocator.h"

#include <mutex>
#include <unordered_map>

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

// The allocations the module owns. The Vulkan memory headers stay in this translation unit, so the rest of the engine
// never sees an allocation: it asks for a buffer or an image and hands the handle back when it is done with it.
std::unordered_map<VkBuffer, VmaAllocation> buffer_allocations;
std::unordered_map<VkImage, VmaAllocation> image_allocations;

// The content is loaded from several threads, so the allocations are too.
std::mutex allocations_mutex;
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

auto create_buffer(const BufferCreateInfo &info, VkBuffer &buffer) -> std::expected<void, MemoryError>
{
    if (allocator == VK_NULL_HANDLE || !info.size)
    {
        return std::unexpected(MemoryError::allocation_failed);
    }

    VkBufferCreateInfo buffer_info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = info.size;
    buffer_info.usage = info.usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocation_info{};
    // A host-visible buffer stays in system memory: the device reads it over the bus, and the memory is not
    // coherent unless it is asked for.
    allocation_info.usage = info.host_visible ? VMA_MEMORY_USAGE_AUTO_PREFER_HOST : VMA_MEMORY_USAGE_AUTO;
    if (info.host_visible)
    {
        // The upload path writes into the buffer and the GPU reads it: host access, sequentially written. A readback
        // buffer is the other way round: the GPU writes it and the host reads it at random.
        allocation_info.flags |= info.host_readable ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                                    : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    }
    if (info.persistently_mapped)
    {
        // The address stays valid until the buffer is destroyed.
        allocation_info.flags |= VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }

    VmaAllocation allocation{};
    VkResult result{VK_SUCCESS};
    {
        // The allocation is under the lock: VMA's vkAllocateMemory needs external synchronization (the Vulkan spec
        // asks for it), and the map of the allocations has to stay in step with it.
        const std::scoped_lock lock{allocations_mutex};
        result = vmaCreateBufferWithAlignment(
            allocator, &buffer_info, &allocation_info, info.alignment, &buffer, &allocation, nullptr);
        if (result == VK_SUCCESS)
        {
            buffer_allocations[buffer] = allocation;
        }
    }
    if (result != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "A Vulkan buffer of {} bytes could not be allocated.", info.size);
        return std::unexpected(MemoryError::allocation_failed);
    }
    return {};
}

auto destroy_buffer(const VkBuffer buffer) -> void
{
    const std::scoped_lock lock{allocations_mutex};
    const auto allocation{buffer_allocations.find(buffer)};
    if (allocation == buffer_allocations.end())
    {
        return;
    }
    vmaDestroyBuffer(allocator, buffer, allocation->second);
    buffer_allocations.erase(allocation);
}

auto mapped_address(const VkBuffer buffer) -> void *
{
    const std::scoped_lock lock{allocations_mutex};
    const auto allocation{buffer_allocations.find(buffer)};
    if (allocation == buffer_allocations.end())
    {
        return nullptr;
    }
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(allocator, allocation->second, &info);
    return info.pMappedData;
}

auto flush_buffer(const VkBuffer buffer) -> void
{
    const std::scoped_lock lock{allocations_mutex};
    const auto allocation{buffer_allocations.find(buffer)};
    if (allocation == buffer_allocations.end())
    {
        return;
    }
    vmaFlushAllocation(allocator, allocation->second, 0, VK_WHOLE_SIZE);
}

auto invalidate_buffer(const VkBuffer buffer) -> void
{
    const std::scoped_lock lock{allocations_mutex};
    const auto allocation{buffer_allocations.find(buffer)};
    if (allocation == buffer_allocations.end())
    {
        return;
    }
    vmaInvalidateAllocation(allocator, allocation->second, 0, VK_WHOLE_SIZE);
}

auto create_image(const ImageCreateInfo &info, VkImage &image) -> std::expected<void, MemoryError>
{
    if (allocator == VK_NULL_HANDLE || !info.image_info)
    {
        return std::unexpected(MemoryError::allocation_failed);
    }

    VmaAllocationCreateInfo allocation_info{};
    allocation_info.usage = info.prefer_device ? VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE : VMA_MEMORY_USAGE_AUTO;
    if (info.dedicated)
    {
        // A render target or a depth buffer: its own memory.
        allocation_info.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    }

    VmaAllocation allocation{};
    VkResult result{VK_SUCCESS};
    {
        // The allocation is under the lock: VMA's vkAllocateMemory needs external synchronization (the Vulkan spec
        // asks for it), and the map of the allocations has to stay in step with it.
        const std::scoped_lock lock{allocations_mutex};
        result = vmaCreateImage(allocator, info.image_info, &allocation_info, &image, &allocation, nullptr);
        if (result == VK_SUCCESS)
        {
            image_allocations[image] = allocation;
        }
    }
    if (result != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "A Vulkan image could not be allocated.");
        return std::unexpected(MemoryError::allocation_failed);
    }
    return {};
}

auto destroy_image(const VkImage image) -> void
{
    const std::scoped_lock lock{allocations_mutex};
    const auto allocation{image_allocations.find(image)};
    if (allocation == image_allocations.end())
    {
        return;
    }
    vmaDestroyImage(allocator, image, allocation->second);
    image_allocations.erase(allocation);
}

auto allocation_count() -> u32
{
    const std::scoped_lock lock{allocations_mutex};
    return static_cast<u32>(buffer_allocations.size() + image_allocations.size());
}

auto destroy_allocator() -> void
{
    if (!buffer_allocations.empty() || !image_allocations.empty())
    {
        log::warning(
            log::Category::vulkan,
            "The Vulkan memory allocator is destroyed with {} buffers and {} images still allocated.",
            buffer_allocations.size(),
            image_allocations.size());
    }
    if (allocator != VK_NULL_HANDLE)
    {
        vmaDestroyAllocator(allocator);
        allocator = VK_NULL_HANDLE;
    }
}

}
