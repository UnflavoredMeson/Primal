// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"
#include "D3D12Resources.h"
#include "Graphics/Camera.h"

#include <memory>
#include <span>

namespace primal::graphics::d3d12
{

struct D3D12FrameInfo
{
    const FrameInfo *info{nullptr};
    const camera::RenderCamera *camera{nullptr};
    D3D12_GPU_VIRTUAL_ADDRESS global_shader_data{0};
    u32 surface_width{0};
    u32 surface_height{0};
    id::id_type surface_id{id::invalid_id};
    id::id_type light_culling_id{id::invalid_id};
    u32 frame_index{0};
};
}

namespace primal::graphics::d3d12::core
{

auto initialize() -> bool;
auto shutdown() -> void;

template <typename T>
constexpr auto release(T *&resource) -> void
{
    if (resource)
    {
        resource->Release();
        resource = nullptr;
    }
}

namespace detail
{
auto deferred_release(IUnknown *resource) -> void;
}

auto deferred_free(std::unique_ptr<u8[]> &resource) -> void;

template <typename T>
constexpr auto deferred_release(T *&resource) -> void
{
    if (resource)
    {
        detail::deferred_release(resource);
        resource = nullptr;
    }
}
auto set_option(RendererOption option, const void *parameter, u32 parameter_size) -> void;
auto get_option(RendererOption option, void *parameter, u32 parameter_size) -> void;

[[nodiscard]] auto device() -> id3d12_device *;
[[nodiscard]] auto rtv_heap() -> DescriptorHeap &;
[[nodiscard]] auto dsv_heap() -> DescriptorHeap &;
[[nodiscard]] auto srv_heap() -> DescriptorHeap &;
[[nodiscard]] auto uav_heap() -> DescriptorHeap &;
[[nodiscard]] auto cbuffer() -> ConstantBuffer &;
[[nodiscard]] auto current_frame_index() -> u32;
auto set_deferred_releases_flag(u32 frame_idx) -> void;

// The command lists of the threads that record the batches:
// - prepare_thread_command_lists(): called by the recording thread before it starts the jobs; creates the lists for
//   the workers and the frame thread.
// - begin_thread_command_list(): called from a job; returns the calling thread's command list for the current frame,
//   with the frame's state set. The caller closes it.
// - execute_thread_command_lists(): called by the recording thread; queues the lists and continues the frame in
//   another of its command lists.
auto prepare_thread_command_lists() -> void;
[[nodiscard]] auto begin_thread_command_list(u32 surface_width, u32 surface_height) -> id3d12_graphics_command_list *;
auto execute_thread_command_lists(id3d12_graphics_command_list *const *const lists, u32 count) -> void;
auto reset_thread_command_lists(u32 frame_idx) -> void;
auto release_thread_command_lists() -> void;

// PRIMAL_D3D12_PARALLEL_RECORDING=0 turns the parallel recording off (for the measurements).
[[nodiscard]] auto parallel_recording_enabled() -> bool;

[[nodiscard]] auto allow_tearing() -> bool;
[[nodiscard]] auto vsync_enabled() -> bool;
[[nodiscard]] auto create_surface(platform::Window window) -> Surface;
[[nodiscard]] auto create_offscreen_surface(u32 width, u32 height) -> Surface;
[[nodiscard]] auto is_offscreen_surface(SurfaceId id) -> bool;
[[nodiscard]] auto offscreen_surface_srv(SurfaceId id) -> u32;
auto request_readback(SurfaceId id, readback_callback callback) -> bool;
auto request_pick(SurfaceId id, u32 x, u32 y, pick_callback callback) -> bool;
auto remove_surface(SurfaceId id) -> void;
auto resize_surface(SurfaceId id, u32 width, u32 height) -> void;
[[nodiscard]] auto surface_width(SurfaceId id) -> u32;
[[nodiscard]] auto surface_height(SurfaceId id) -> u32;
// One frame on every surface of the span: one wait for the GPU, one submission and one present for all of them.
auto render_frame(std::span<const SurfaceFrame> frames) -> void;
}
