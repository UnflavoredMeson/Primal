// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"
#include "D3D12Resources.h"

namespace primal::graphics::d3d12
{

namespace camera
{
class d3d12_camera;
}

struct d3d12_frame_info
{
    const FrameInfo *info{nullptr};
    camera::d3d12_camera *camera{nullptr};
    D3D12_GPU_VIRTUAL_ADDRESS global_shader_data{0};
    u32 surface_width{0};
    u32 surface_height{0};
    id::id_type light_culling_id{id::invalid_id};
    u32 frame_index{0};
};
}

namespace primal::graphics::d3d12::core
{

bool initialize();
void shutdown();

template <typename T>
constexpr void release(T *&resource)
{
    if (resource)
    {
        resource->Release();
        resource = nullptr;
    }
}

namespace detail
{
void deferred_release(IUnknown *resource);
}

template <typename T>
constexpr void deferred_release(T *&resource)
{
    if (resource)
    {
        detail::deferred_release(resource);
        resource = nullptr;
    }
}
void set_option(RendererOption::Option option, const void *const parameter, u32 parameter_size);
void get_option(RendererOption::Option option, void *const parameter, u32 parameter_size);

[[nodiscard]] id3d12_device *device();
[[nodiscard]] descriptor_heap &rtv_heap();
[[nodiscard]] descriptor_heap &dsv_heap();
[[nodiscard]] descriptor_heap &srv_heap();
[[nodiscard]] descriptor_heap &uav_heap();
[[nodiscard]] constant_buffer &cbuffer();
[[nodiscard]] u32 current_frame_index();
void set_deferred_releases_flag(u32 frame_idx);

[[nodiscard]] bool allow_tearing();
[[nodiscard]] bool vsync_enabled();
[[nodiscard]] Surface create_surface(platform::Window window);
void remove_surface(SurfaceId id);
void resize_surface(SurfaceId id, u32, u32);
[[nodiscard]] u32 surface_width(SurfaceId id);
[[nodiscard]] u32 surface_height(SurfaceId id);
void render_surface(SurfaceId id, FrameInfo info);
}
