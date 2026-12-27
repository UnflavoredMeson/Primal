// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Graphics/Camera.h"
#include "VulkanCommonHeaders.h"
#include "VulkanHelpers.h"
#include "VulkanResources.h"
#include "VulkanSurface.h"

#include <span>
#include <string>

namespace primal::graphics::vulkan
{

// One surface's view in a frame: what the passes need (the counterpart of d3d12::D3D12FrameInfo).
struct VulkanFrameInfo
{
    const FrameInfo *info{nullptr};
    const camera::RenderCamera *camera{nullptr}; // null when the surface has no camera (nothing is drawn then)
    vkx::BufferRange global_shader_data{};       // hlsl::GlobalShaderData in the frame's constant buffer
    u32 surface_width{0};
    u32 surface_height{0};
    id::id_type surface_id{id::invalid_id};
    id::id_type light_culling_id{id::invalid_id}; // the surface's culler (the tiled light culling)
    u32 frame_index{0};
};

}

namespace primal::graphics::vulkan::core
{

auto initialize() -> bool;
auto shutdown() -> void;

auto set_option(RendererOption option, const void *const parameter, u32 parameter_size) -> void;
auto get_option(RendererOption option, void *const parameter, u32 parameter_size) -> void;

auto create_surface(platform::Window window) -> Surface;
auto create_offscreen_surface(u32 width, u32 height) -> Surface;
[[nodiscard]] auto is_offscreen_surface(SurfaceId id) -> bool;
// The offscreen surface's texture as a slot in the resource heap; u32_invalid_id if `id` is not a live offscreen
// surface.
[[nodiscard]] auto offscreen_surface_srv(SurfaceId id) -> u32;
// Copies an offscreen surface's picture back after the UI pass and hands it to the callback at the end of a later
// render_frame(). False for a window's surface.
auto request_readback(SurfaceId id, readback_callback callback) -> bool;
// Finds the entity whose mesh is under the pixel, with the same timing. False: there is no such surface.
auto request_pick(SurfaceId id, u32 x, u32 y, pick_callback callback) -> bool;
auto remove_surface(SurfaceId id) -> void;
auto resize_surface(SurfaceId id, u32 width, u32 height) -> void;
[[nodiscard]] auto surface_width(SurfaceId id) -> u32;
[[nodiscard]] auto surface_height(SurfaceId id) -> u32;
// One frame on every surface of the span: one wait for the GPU, one submission and one present for all of them.
auto render_frame(std::span<const SurfaceFrame> frames) -> void;

[[nodiscard]] auto validation_stats() -> ValidationStats;

// The device the backend runs on.
[[nodiscard]] auto device() -> VkDevice;

// The physical device the backend runs on: the format support is asked of it.
[[nodiscard]] auto physical_device() -> VkPhysicalDevice;

// The queue family the backend uses: it has graphics and compute.
[[nodiscard]] auto queue_family() -> u32;

// The bindless resource heap (set 1, binding 2): the counterpart of D3D12's shader-visible descriptor heap.
[[nodiscard]] auto srv_heap() -> DescriptorHeap &;

// The samplers the shaders use. They are the D3D12 static samplers: point, linear and anisotropic.
[[nodiscard]] auto static_sampler(vkx::StaticSampler::Type type) -> VkSampler;

// The alignment a storage buffer's descriptor offset needs: the device's limit, but never less than 16.
[[nodiscard]] auto storage_buffer_offset_alignment() -> u32;

// How many descriptors the device lets one push descriptor set carry.
[[nodiscard]] auto max_push_descriptors() -> u32;

// The timeline fence's counter starts again with the backend: a stale value from a previous session hangs the
// restart.
auto reset_timeline_fence_value() -> void;

// The frame in flight: the slot of the frame that is being recorded.
[[nodiscard]] auto current_frame_index() -> u32;

// The frame's constant buffer: the global data, the per-object data and the material data.
[[nodiscard]] auto cbuffer() -> ConstantBuffer &;

// The command pools of the threads that record the secondary command buffers:
// - prepare_thread_command_pools(): called by the recording thread before it starts the jobs; creates the pools
//   for the workers and the frame thread.
// - begin_secondary(): called from a job; returns a begun secondary command buffer of the calling thread's pool for
//   the current frame. The caller ends it.
auto prepare_thread_command_pools() -> void;
[[nodiscard]] auto begin_secondary(const VkCommandBufferInheritanceInfo &inheritance) -> VkCommandBuffer;

// PRIMAL_VULKAN_PARALLEL_RECORDING=0 turns the parallel recording off (for the measurements).
[[nodiscard]] auto parallel_recording_enabled() -> bool;

// Submits to the graphics queue. The queue is locked, because the content is loaded from several threads.
auto submit_to_graphics_queue(const VkSubmitInfo &info) -> VkResult;

// The same, with a timeline fence: the value is taken under the queue's lock, so the values follow the submission
// order. A timeline semaphore keeps the highest value that was signalled and signalling a lower one does nothing,
// so the value has to be taken when the submit is queued, not before.
auto submit_to_graphics_queue(const VkSubmitInfo &info, VkSemaphore fence, u64 &fence_value) -> VkResult;

// A resource that is freed now is really destroyed a few frames later, so a pending frame never reads it.
auto deferred_release(VkBuffer buffer) -> void;
auto deferred_release(VkImage image) -> void;
auto deferred_release(VkImageView view) -> void;
auto deferred_release(VkSampler sampler) -> void;
auto deferred_release(VkShaderModule module) -> void;
auto deferred_release(VkDescriptorPool pool) -> void;
auto deferred_release(VkDescriptorSetLayout layout) -> void;
auto deferred_release(VkPipelineLayout layout) -> void;
auto deferred_release(VkPipeline pipeline) -> void;

// The heap's slots are freed a few frames later too: the core frees them when the frame they were freed in is done.
auto set_deferred_releases_flag(u32 frame_idx) -> void;

// Names an object, so the validation layer's messages say what they are about. Nothing happens without the debug
// utils extension.
auto set_name(VkObjectType type, u64 object, const std::string &name) -> void;

// Labels the commands recorded while the label lives (a pass, for RenderDoc). Nothing happens without the debug
// utils extension.
auto begin_marker(VkCommandBuffer cmd, const char *name) -> void;
auto end_marker(VkCommandBuffer cmd) -> void;

}

namespace primal::graphics::vulkan::vkx
{

// Labels the commands recorded while it lives (a pass, for RenderDoc).
class ScopedMarker
{
  public:
    ScopedMarker(const VkCommandBuffer cmd, const char *const name)
        : _cmd{cmd}
    {
        core::begin_marker(_cmd, name);
    }
    ~ScopedMarker()
    {
        core::end_marker(_cmd);
    }
    ScopedMarker(const ScopedMarker &) = delete;
    ScopedMarker(ScopedMarker &&) = delete;
    auto operator=(const ScopedMarker &) -> ScopedMarker & = delete;
    auto operator=(ScopedMarker &&) -> ScopedMarker & = delete;

  private:
    VkCommandBuffer _cmd{VK_NULL_HANDLE};
};

}
