// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanUpload.h"

#include "VulkanCore.h"
#include "VulkanMemoryAllocator.h"

#include <mutex>
#include <thread>

namespace primal::graphics::vulkan::upload
{
namespace
{

// The upload frames: four, so several uploads can be in flight at once. Each has a command pool, a command buffer
// and a staging buffer. One timeline semaphore is the fence for all four.
constexpr u32 upload_frame_count{4};

struct UploadFrame
{
    VkCommandPool pool{VK_NULL_HANDLE};
    VkCommandBuffer buffer{VK_NULL_HANDLE};
    VkBuffer upload_buffer{VK_NULL_HANDLE};
    bool in_use{false};
};

UploadFrame upload_frames[upload_frame_count];
u32 next_frame{0};
VkSemaphore upload_fence{VK_NULL_HANDLE};
std::mutex frame_mutex;

// Takes a free frame. The frames are few and the wait is short: the copy of the frame that frees one has finished
// by then.
auto take_frame() -> u32
{
    for (;;)
    {
        {
            const std::scoped_lock lock{frame_mutex};
            for (u32 i{0}; i < upload_frame_count; ++i)
            {
                const u32 candidate{(next_frame + i) % upload_frame_count};
                if (!upload_frames[candidate].in_use)
                {
                    upload_frames[candidate].in_use = true;
                    next_frame = (candidate + 1) % upload_frame_count;
                    return candidate;
                }
            }
        }
        std::this_thread::yield();
    }
}

}

VulkanUploadContext::VulkanUploadContext(const u32 aligned_size)
{
    assert(aligned_size);

    const u32 frame{take_frame()};
    UploadFrame &upload_frame{upload_frames[frame]};

    // The staging buffer: host-visible and mapped, so the CPU writes into it and the GPU reads from it.
    const memory::BufferCreateInfo buffer_info{
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .size = aligned_size,
        .alignment = 0,
        .host_visible = true,
        .persistently_mapped = true,
    };

    VkBuffer buffer{VK_NULL_HANDLE};
    if (!memory::create_buffer(buffer_info, buffer))
    {
        const std::scoped_lock lock{frame_mutex};
        upload_frame.in_use = false;
        return;
    }
    upload_frame.upload_buffer = buffer;
    _upload_buffer = buffer;
    _cpu_address = memory::mapped_address(buffer);
    assert(_cpu_address);

    ::vkResetCommandPool(core::device(), upload_frame.pool, 0);

    VkCommandBufferBeginInfo begin_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (::vkBeginCommandBuffer(upload_frame.buffer, &begin_info) != VK_SUCCESS)
    {
        memory::destroy_buffer(_upload_buffer);
        const std::scoped_lock lock{frame_mutex};
        upload_frame.upload_buffer = VK_NULL_HANDLE;
        upload_frame.in_use = false;
        _upload_buffer = VK_NULL_HANDLE;
        _cpu_address = nullptr;
        return;
    }

    _command_buffer = upload_frame.buffer;
    _frame_index = frame;
}

auto VulkanUploadContext::end_upload() -> void
{
    assert(_frame_index != u32_invalid_id);

    // The CPU's writes to the staging buffer are visible to the device: the memory is not coherent unless it is
    // asked for.
    memory::flush_buffer(_upload_buffer);

    // The copies are visible to everything submitted after them.
    VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;

    VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    ::vkCmdPipelineBarrier2(_command_buffer, &dependency);
    ::vkEndCommandBuffer(_command_buffer);

    // The fence: the submit takes the value (under the queue's lock, so the values follow the submission order) and
    // signals the timeline semaphore with it.
    VkSubmitInfo submit_info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &_command_buffer;

    const VkResult result{core::submit_to_graphics_queue(submit_info, upload_fence, _fence_value)};
    if (result != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "The upload submit failed with {}.", vk_result_name(result));
    }
    else
    {
        // Wait for the copy: the staging buffer is freed right after it.
        VkSemaphoreWaitInfo wait_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
        wait_info.semaphoreCount = 1;
        wait_info.pSemaphores = &upload_fence;
        wait_info.pValues = &_fence_value;
        ::vkWaitSemaphores(core::device(), &wait_info, UINT64_MAX);
    }

    memory::destroy_buffer(_upload_buffer);

    {
        const std::scoped_lock lock{frame_mutex};
        upload_frames[_frame_index].in_use = false;
        upload_frames[_frame_index].upload_buffer = VK_NULL_HANDLE;
    }

    _command_buffer = VK_NULL_HANDLE;
    _upload_buffer = VK_NULL_HANDLE;
    _cpu_address = nullptr;
    _frame_index = u32_invalid_id;
}

auto initialize() -> bool
{
    const VkDevice device{core::device()};
    if (device == VK_NULL_HANDLE)
    {
        return false;
    }

    for (u32 i{0}; i < upload_frame_count; ++i)
    {
        UploadFrame &frame{upload_frames[i]};

        VkCommandPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool_info.queueFamilyIndex = core::queue_family();
        pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        if (::vkCreateCommandPool(device, &pool_info, nullptr, &frame.pool) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkCreateCommandPool failed for the upload frames.");
            return false;
        }

        VkCommandBufferAllocateInfo buffer_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        buffer_info.commandPool = frame.pool;
        buffer_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        buffer_info.commandBufferCount = 1;
        if (::vkAllocateCommandBuffers(device, &buffer_info, &frame.buffer) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkAllocateCommandBuffers failed for the upload frames.");
            return false;
        }
    }

    // The fence: one timeline semaphore for all the frames.
    VkSemaphoreTypeCreateInfo type_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type_info.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    type_info.initialValue = 0;

    VkSemaphoreCreateInfo semaphore_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    semaphore_info.pNext = &type_info;
    if (::vkCreateSemaphore(device, &semaphore_info, nullptr, &upload_fence) != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "vkCreateSemaphore failed for the upload fence.");
        return false;
    }

    return true;
}

auto shutdown() -> void
{
    const VkDevice device{core::device()};
    if (device == VK_NULL_HANDLE)
    {
        return;
    }

    for (UploadFrame &frame : upload_frames)
    {
        if (frame.upload_buffer != VK_NULL_HANDLE)
        {
            memory::destroy_buffer(frame.upload_buffer);
            frame.upload_buffer = VK_NULL_HANDLE;
        }
        if (frame.pool != VK_NULL_HANDLE)
        {
            ::vkDestroyCommandPool(device, frame.pool, nullptr);
            frame.pool = VK_NULL_HANDLE;
        }
        frame.buffer = VK_NULL_HANDLE;
        frame.in_use = false;
    }
    next_frame = 0;

    if (upload_fence != VK_NULL_HANDLE)
    {
        ::vkDestroySemaphore(device, upload_fence, nullptr);
        upload_fence = VK_NULL_HANDLE;
    }

    // The fence value starts again with the backend: a stale value from a previous session hangs the restart.
    core::reset_timeline_fence_value();
}

}
