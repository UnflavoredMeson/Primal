// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Port of Direct3D12/D3D12Light.cpp (Copyright (c) Arash Khatami): the GPU copies of the shared light sets
// (Graphics/Lights.h), uploaded through the staging path.
#include "VulkanLight.h"

#include "Graphics/Lights.h"
#include "Utilities/Vector.h"
#include "VulkanContent.h"
#include "VulkanCore.h"
#include "VulkanResources.h"
#include "VulkanUpload.h"

#include <array>
#include <cstring>

namespace primal::graphics::vulkan::light
{
namespace
{

[[nodiscard]] auto fallback_range() -> vkx::BufferRange;

// A light set's GPU buffers for one frame in flight. The CPU writes the shared module's copy, then upload() copies
// the buffers into their GPU copies.
class VulkanLightBuffer final : public graphics::light::LightBuffers
{
  public:
    VulkanLightBuffer() = default;

    auto release() -> void
    {
        for (u32 i{0}; i < count; ++i)
        {
            _buffers[i].buffer.release();
            _buffers[i].cpu_data.clear();
        }
    }

    [[nodiscard]] auto non_cullable_lights() const -> vkx::BufferRange
    {
        return range(non_cullable_light);
    }
    [[nodiscard]] auto cullable_lights() const -> vkx::BufferRange
    {
        return range(cullable_light);
    }
    [[nodiscard]] auto culling_info() const -> vkx::BufferRange
    {
        return range(Type::culling_info);
    }
    [[nodiscard]] auto bounding_spheres() const -> vkx::BufferRange
    {
        return range(Type::bounding_spheres);
    }

    // Copies every existing buffer into its GPU copy through the upload path.
    auto upload() -> void
    {
        u64 total_size{0};
        for (u32 i{0}; i < count; ++i)
        {
            total_size += _buffers[i].buffer.size();
        }
        if (!total_size)
        {
            return;
        }
        assert(total_size <= u32_invalid_id);

        upload::VulkanUploadContext context{static_cast<u32>(total_size)};
        if (!context.is_valid())
        {
            log::error(log::Category::vulkan, "The light buffers' upload could not be made.");
            return;
        }

        u8 *const staging{static_cast<u8 *>(context.cpu_address())};
        u32 staging_offset{0};
        for (u32 i{0}; i < count; ++i)
        {
            const VulkanBuffer &buffer{_buffers[i].buffer};
            if (!buffer.buffer() || !buffer.size())
            {
                continue;
            }
            std::memcpy(staging + staging_offset, _buffers[i].cpu_data.data(), buffer.size());
            const VkBufferCopy region{.srcOffset = staging_offset, .dstOffset = 0, .size = buffer.size()};
            ::vkCmdCopyBuffer(context.command_buffer(), context.upload_buffer(), buffer.buffer(), 1, &region);
            staging_offset += buffer.size();
        }
        context.end_upload();
    }

  private:
    struct LightBuffer
    {
        VulkanBuffer buffer;
        utl::vector<u8> cpu_data;
    };

    [[nodiscard]] auto size(const Type type) const -> u32 override
    {
        return static_cast<u32>(_buffers[type].cpu_data.size());
    }

    [[nodiscard]] auto cpu_address(const Type type) const -> u8 * override
    {
        return _buffers[type].cpu_data.data();
    }

    auto resize(const Type type, const u32 size) -> void override
    {
        assert(type < count);
        if (!size)
        {
            return;
        }
        const u32 aligned_size{static_cast<u32>(math::align_size_up<ConstantBuffer::alignment>(size))};
        if (_buffers[type].cpu_data.size() >= aligned_size)
        {
            return;
        }

        _buffers[type].cpu_data.resize(aligned_size, 0);
        VulkanBufferInitInfo buffer_info{ConstantBuffer::get_default_init_info(aligned_size)};
        buffer_info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        _buffers[type].buffer = VulkanBuffer{buffer_info, false};
        if (!_buffers[type].buffer.buffer())
        {
            log::error(log::Category::vulkan, "A light buffer of {} bytes could not be made.", aligned_size);
            return;
        }
        vkx::set_name(
            _buffers[type].buffer.buffer(),
            type == non_cullable_light   ? "Non-cullable Light Buffer"
            : type == cullable_light     ? "Cullable Light Buffer"
            : type == Type::culling_info ? "Light Culling Info Buffer"
                                         : "Bounding Spheres Buffer");
    }

    [[nodiscard]] auto range(const Type type) const -> vkx::BufferRange
    {
        const VulkanBuffer &buffer{_buffers[type].buffer};
        return buffer.buffer() ? buffer.range() : fallback_range();
    }

    LightBuffer _buffers[count]{};
};

// The light set's buffers, one set per frame in flight: the surfaces of a frame share the frame's light set.
VulkanLightBuffer light_buffers[frame_buffer_count];

VulkanBuffer fallback_buffer;

// Set-0 descriptors need a valid buffer even when the light set has none of a kind; the shaders read nothing then
// (the light count is zero).
auto fallback_range() -> vkx::BufferRange
{
    return fallback_buffer.buffer() ? fallback_buffer.range() : vkx::BufferRange{};
}

[[nodiscard]] auto buffers_of(const VulkanFrameInfo &vulkan_info) -> VulkanLightBuffer &
{
    assert(vulkan_info.frame_index < frame_buffer_count);
    return light_buffers[vulkan_info.frame_index];
}

}

auto initialize() -> bool
{
    // The buffer set 0 points a light binding at when the set has no lights of that kind. It is zeroed so nothing a
    // shader reads by mistake sees stale memory.
    constexpr u32 fallback_size{ConstantBuffer::alignment};
    const std::array<u8, fallback_size> zeros{};
    VulkanBufferInitInfo fallback_info{ConstantBuffer::get_default_init_info(fallback_size)};
    fallback_info.data = zeros.data();
    fallback_buffer = VulkanBuffer{fallback_info, true};
    if (!fallback_buffer.buffer())
    {
        log::error(log::Category::vulkan, "The light buffers' fallback buffer could not be made.");
        return false;
    }
    vkx::set_name(fallback_buffer.buffer(), "Light Buffer Fallback");

    return graphics::light::initialize(&content::texture::get_descriptor_indices);
}

auto shutdown() -> void
{
    graphics::light::shutdown();

    for (VulkanLightBuffer &buffers : light_buffers)
    {
        buffers.release();
    }
    fallback_buffer.release();
}

auto update_light_buffers(const VulkanFrameInfo &vulkan_info) -> void
{
    assert(vulkan_info.info);
    VulkanLightBuffer &buffers{buffers_of(vulkan_info)};
    buffers.update(vulkan_info.info->light_set_key);
    buffers.upload();
}

auto non_cullable_light_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange
{
    return buffers_of(vulkan_info).non_cullable_lights();
}

auto cullable_light_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange
{
    return buffers_of(vulkan_info).cullable_lights();
}

auto culling_info_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange
{
    return buffers_of(vulkan_info).culling_info();
}

auto bounding_spheres_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange
{
    return buffers_of(vulkan_info).bounding_spheres();
}

}
