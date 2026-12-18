// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Utilities/Vector.h"
#include "VulkanCommonHeaders.h"

namespace primal::graphics::vulkan
{

// What a surface needs to create its VkSurfaceKHR and its swapchain.
struct SurfaceCreateInfo
{
    VkInstance instance{VK_NULL_HANDLE};
    VkPhysicalDevice physical_device{VK_NULL_HANDLE};
    VkDevice device{VK_NULL_HANDLE};
    u32 queue_family{0};
    bool vsync{true};
};

// A window's VkSurfaceKHR and swapchain (the counterpart of D3D12Surface).
class VulkanSurface
{
  public:
    // Upper bound for the number of swapchain images (three are asked for; drivers may give more).
    constexpr static u32 max_image_count{8};

    explicit VulkanSurface(platform::Window window)
        : _window{window}
    {
        assert(_window.handle());
    }
    DISABLE_COPY_AND_MOVE(VulkanSurface);
    ~VulkanSurface()
    {
        release();
    }

    // Creates the VkSurfaceKHR from the window's native handle and the swapchain.
    auto create(const SurfaceCreateInfo &info) -> bool;
    // Makes the semaphores the image acquisitions are signalled with.
    auto create_image_acquired_semaphores() -> bool;
    // Recreates the swapchain for the window's current size. The caller must have made sure the GPU is done with the
    // old images.
    auto resize(const SurfaceCreateInfo &info) -> bool;
    // Makes the VkSurfaceKHR again (the compositor replaced it) and the swapchain with it.
    auto recreate_surface(const SurfaceCreateInfo &info) -> bool;
    // True when the swapchain doesn't match the window's size or the vsync option any more.
    [[nodiscard]] auto needs_resize(const bool vsync) const -> bool;
    // True when the compositor replaced the window's surface.
    [[nodiscard]] auto surface_lost() const -> bool
    {
        return _surface_lost;
    }
    // Acquires the next image of the swapchain; the semaphore is signalled when the image can be rendered to. Returns
    // false when there is nothing to render to (a minimized window, or a swapchain that has to be recreated).
    [[nodiscard]] auto acquire_next_image(VkSemaphore semaphore, u32 &image_index) -> bool;
    // What vkQueuePresentKHR returned for this surface.
    auto present_result(VkResult result) -> void;

    [[nodiscard]] auto image_view(const u32 index) const -> VkImageView
    {
        assert(index < _image_views.size());
        return _image_views[index];
    }
    [[nodiscard]] auto image(const u32 index) const -> VkImage
    {
        assert(index < _images.size());
        return _images[index];
    }
    // The semaphore vkAcquireNextImageKHR signals, one per frame index: the frame's submit waits on the one of the
    // frame it renders, so every surface of a frame needs its own.
    [[nodiscard]] auto image_acquired_semaphore(const u32 frame_index) const -> VkSemaphore
    {
        assert(frame_index < frame_buffer_count);
        return _image_acquired[frame_index];
    }
    [[nodiscard]] auto present_semaphore(const u32 index) const -> VkSemaphore
    {
        assert(index < _present_semaphores.size());
        return _present_semaphores[index];
    }
    // Makes the present semaphore of an image again: the submit that was supposed to signal it failed, and the
    // next present of that image would wait for a signal that never comes.
    auto reset_present_semaphore(u32 index) -> void;
    [[nodiscard]] auto swapchain() const -> VkSwapchainKHR
    {
        return _swapchain;
    }
    [[nodiscard]] auto format() const -> VkFormat
    {
        return _format;
    }
    // The surface's culler: the tiled light culling is per surface, because it depends on the surface's camera and
    // size. Invalid before create() and after release().
    [[nodiscard]] auto light_culling_id() const -> id::id_type
    {
        return _light_culling_id;
    }
    [[nodiscard]] auto width() const -> u32
    {
        return _extent.width;
    }
    [[nodiscard]] auto height() const -> u32
    {
        return _extent.height;
    }

  private:
    auto release() -> void;
    auto release_swapchain() -> void;
    auto create_swapchain(const SurfaceCreateInfo &info) -> bool;

    platform::Window _window;
    VkInstance _instance{VK_NULL_HANDLE};
    VkDevice _device{VK_NULL_HANDLE};
    VkSurfaceKHR _surface{VK_NULL_HANDLE};
    VkSwapchainKHR _swapchain{VK_NULL_HANDLE};
    VkFormat _format{VK_FORMAT_UNDEFINED};
    VkExtent2D _extent{.width = 0, .height = 0};
    // The extent the window asked for, before it was clamped to what the window system allows.
    VkExtent2D _requested_extent{.width = 0, .height = 0};
    utl::vector<VkImage> _images;
    utl::vector<VkImageView> _image_views;
    utl::vector<VkSemaphore> _present_semaphores;
    VkSemaphore _image_acquired[frame_buffer_count]{};
    id::id_type _light_culling_id{id::invalid_id};
    u32 _create_failures{0};
    bool _vsync{true};
    bool _out_of_date{false};
    bool _surface_lost{false};
};
}
