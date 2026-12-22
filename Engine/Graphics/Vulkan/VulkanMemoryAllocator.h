// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"

#include <expected>

namespace primal::graphics::vulkan::memory
{

enum class MemoryError : u8
{
    allocation_failed,
    no_allocation,
};

// A buffer and its memory. The module keeps the allocation, so the Vulkan memory headers stay out of the rest of the
// engine.
struct BufferCreateInfo
{
    VkBufferUsageFlags usage{0};
    u32 size{0};
    u32 alignment{0};
    bool host_visible{false};
    bool persistently_mapped{false};
    // The host reads the buffer (the GPU writes it): random host access instead of sequential write.
    bool host_readable{false};
};

// An image and its memory.
struct ImageCreateInfo
{
    const VkImageCreateInfo *image_info{nullptr};
    bool prefer_device{true};
    bool dedicated{false};
};

// Creates a buffer and its memory. The buffer is empty: the content layer fills it through the upload path.
[[nodiscard]] auto create_buffer(const BufferCreateInfo &info, VkBuffer &buffer) -> std::expected<void, MemoryError>;
// Destroys the buffer and frees its memory.
auto destroy_buffer(VkBuffer buffer) -> void;
// The address of a persistently mapped buffer.
[[nodiscard]] auto mapped_address(VkBuffer buffer) -> void *;

// Makes the CPU's writes to a host-visible buffer visible to the device. The memory is not coherent unless it is
// asked for, and the allocator does not do it by itself.
auto flush_buffer(VkBuffer buffer) -> void;
// Brings the device's writes to a host-visible buffer back to the host.
auto invalidate_buffer(VkBuffer buffer) -> void;

[[nodiscard]] auto create_image(const ImageCreateInfo &info, VkImage &image) -> std::expected<void, MemoryError>;
auto destroy_image(VkImage image) -> void;

auto create_allocator(VkInstance instance, VkPhysicalDevice physical_device, VkDevice device) -> bool;
auto destroy_allocator() -> void;

// The number of allocations the module still holds: zero when everything is freed.
[[nodiscard]] PRIMAL_API auto allocation_count() -> u32;

}
