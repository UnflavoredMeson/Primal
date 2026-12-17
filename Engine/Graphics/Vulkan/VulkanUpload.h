// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"

namespace primal::graphics::vulkan::upload
{

// Staging uploads (counterpart of D3D12Upload.h). Usage, from any thread:
//     upload::VulkanUploadContext context{ size };
//     memcpy(context.cpu_address(), data, size);
//     vkCmdCopyBuffer(context.command_buffer(), context.upload_buffer(), destination, ...);
//     context.end_upload(); // submits, waits for the copy, frees the staging buffer
// The uploads go to the graphics queue (no queue family ownership transfers needed). end_upload() records a barrier
// that makes the copies visible to everything submitted later, so callers only transition images (to their final
// layout) themselves.
class VulkanUploadContext
{
  public:
    explicit VulkanUploadContext(u32 aligned_size);
    DISABLE_COPY_AND_MOVE(VulkanUploadContext);
    ~VulkanUploadContext()
    {
        // The frame is given back when the upload ended; a context that is thrown away gives it back too, so the
        // next upload doesn't wait for a frame that never finishes.
        if (_frame_index != u32_invalid_id)
        {
            end_upload();
        }
    }

    auto end_upload() -> void;

    // False when the staging buffer or the command buffer could not be made: there is nothing to write into.
    [[nodiscard]] constexpr auto is_valid() const -> bool
    {
        return _frame_index != u32_invalid_id && _cpu_address != nullptr;
    }

    [[nodiscard]] constexpr auto command_buffer() const -> VkCommandBuffer
    {
        return _command_buffer;
    }
    [[nodiscard]] constexpr auto upload_buffer() const -> VkBuffer
    {
        return _upload_buffer;
    }
    [[nodiscard]] constexpr auto cpu_address() const -> void *
    {
        return _cpu_address;
    }

  private:
    VkCommandBuffer _command_buffer{VK_NULL_HANDLE};
    VkBuffer _upload_buffer{VK_NULL_HANDLE};
    void *_cpu_address{nullptr};
    u64 _fence_value{0};
    u32 _frame_index{u32_invalid_id};
};

auto initialize() -> bool;
auto shutdown() -> void;

}
