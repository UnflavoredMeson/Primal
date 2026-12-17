// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12Light.h"

#include "D3D12Content.h"
#include "D3D12Core.h"

namespace primal::graphics::d3d12::light
{
namespace
{

class D3D12LightBuffer final : public graphics::light::LightBuffers
{
  public:
    D3D12LightBuffer() = default;

    auto release() -> void
    {
        for (u32 i{0}; i < count; ++i)
        {
            _buffers[i].buffer.release();
            _buffers[i].cpu_address = nullptr;
        }
    }

    [[nodiscard]] auto non_cullable_lights() const -> D3D12_GPU_VIRTUAL_ADDRESS
    {
        return _buffers[non_cullable_light].buffer.gpu_address();
    }

    [[nodiscard]] auto cullable_lights() const -> D3D12_GPU_VIRTUAL_ADDRESS
    {
        return _buffers[cullable_light].buffer.gpu_address();
    }

    [[nodiscard]] auto culling_info() const -> D3D12_GPU_VIRTUAL_ADDRESS
    {
        return _buffers[Type::culling_info].buffer.gpu_address();
    }

    [[nodiscard]] auto bounding_spheres() const -> D3D12_GPU_VIRTUAL_ADDRESS
    {
        return _buffers[Type::bounding_spheres].buffer.gpu_address();
    }

  private:
    struct LightBuffer
    {
        D3D12Buffer buffer;
        u8 *cpu_address{nullptr};
    };

    [[nodiscard]] auto size(const Type type) const -> u32 override
    {
        return _buffers[type].buffer.size();
    }

    [[nodiscard]] auto cpu_address(const Type type) const -> u8 * override
    {
        return _buffers[type].cpu_address;
    }

    auto resize(const Type type, const u32 size) -> void override
    {
        assert(type < count);
        if (!size ||
            _buffers[type].buffer.size() >= math::align_size_up<D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT>(size))
        {
            return;
        }

        _buffers[type].buffer = D3D12Buffer{ConstantBuffer::get_default_init_info(size), true};
        NAME_D3D12_OBJECT_INDEXED(
            _buffers[type].buffer.buffer(),
            core::current_frame_index(),
            type == non_cullable_light   ? L"Non-cullable Light Buffer"
            : type == cullable_light     ? L"Cullable Light Buffer"
            : type == Type::culling_info ? L"Light Culling Info Buffer"
                                         : L"Bounding Spheres Buffer");

        const D3D12_RANGE range{};
        DXCall(_buffers[type].buffer.buffer()->Map(0, &range, reinterpret_cast<void **>(&_buffers[type].cpu_address)));
        assert(_buffers[type].cpu_address);
    }

    LightBuffer _buffers[count]{};
};

D3D12LightBuffer light_buffers[frame_buffer_count];
}

auto initialize() -> bool
{
    return graphics::light::initialize(&content::texture::get_descriptor_indices);
}

auto shutdown() -> void
{
    graphics::light::shutdown();

    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        light_buffers[i].release();
    }
}

auto update_light_buffers(const D3D12FrameInfo &d3d12_info) -> void
{
    light_buffers[d3d12_info.frame_index].update(d3d12_info.info->light_set_key);
}

auto non_cullable_light_buffer(const u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS
{
    const D3D12LightBuffer &light_buffer{light_buffers[frame_index]};
    return light_buffer.non_cullable_lights();
}

auto cullable_light_buffer(const u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS
{
    const D3D12LightBuffer &light_buffer{light_buffers[frame_index]};
    return light_buffer.cullable_lights();
}

auto culling_info_buffer(const u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS
{
    const D3D12LightBuffer &light_buffer{light_buffers[frame_index]};
    return light_buffer.culling_info();
}

auto bounding_spheres_buffer(const u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS
{
    const D3D12LightBuffer &light_buffer{light_buffers[frame_index]};
    return light_buffer.bounding_spheres();
}
}
