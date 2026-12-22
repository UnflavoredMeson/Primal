// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "VulkanSurface.h"

#include "Platform/PlatformTypes.h"
#include "VulkanLightCulling.h"
#include "VulkanUpload.h"

#include <algorithm>
#include <utility>

#if PRIMAL_PLATFORM_LINUX
// The window-system surface extensions. Declare the few X11 types the Vulkan headers need instead of including
// Xlib.h: it defines macros (None, Bool, Status) that clash with the engine's.
// NOLINTBEGIN(modernize-use-using, readability-identifier-naming): spelled like Xlib.h
typedef struct _XDisplay Display;
typedef unsigned long XID;
typedef XID Window;
typedef unsigned long VisualID;
// NOLINTEND(modernize-use-using, readability-identifier-naming)
#include <vulkan/vulkan_wayland.h>
#include <vulkan/vulkan_xlib.h>
#elif PRIMAL_PLATFORM_WINDOWS
#include <vulkan/vulkan_win32.h>
#endif

namespace primal::graphics::vulkan
{
namespace
{

// The swapchain formats, in order of preference. The renderer writes linear values.
// 1. FP16 scRGB: the same back buffer as D3D12 (default_back_buffer_format), linear, values above 1 for HDR. It
//    needs VK_EXT_swapchain_colorspace and a window system that offers it.
// 2. 8-bit *_SRGB: the hardware encodes the linear values to sRGB when they are written. Looks the same in SDR.
constexpr VkSurfaceFormatKHR preferred_formats[]{
    {.format = VK_FORMAT_R16G16B16A16_SFLOAT, .colorSpace = VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT},
    {.format = VK_FORMAT_B8G8R8A8_SRGB, .colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    {.format = VK_FORMAT_R8G8B8A8_SRGB, .colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
};

// The number of swapchain images to ask for: one being presented, one queued, one to render to.
constexpr u32 desired_image_count{3};

// How many times in a row the swapchain may fail to be created before the backend gives up on that window. The
// window system can refuse the size for a while (a minimized window, a compositor transition); a driver that keeps
// refusing must not turn into a recreate and a log line every frame.
constexpr u32 max_create_failures{3};

auto choose_surface_format(const VkPhysicalDevice physical_device, const VkSurfaceKHR surface) -> VkSurfaceFormatKHR
{
    u32 count{0};
    ::vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &count, nullptr);
    utl::vector<VkSurfaceFormatKHR> formats(count);
    if (count)
    {
        ::vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &count, formats.data());
    }

    for (const VkSurfaceFormatKHR &preferred : preferred_formats)
    {
        for (const VkSurfaceFormatKHR &format : formats)
        {
            if (format.format == preferred.format && format.colorSpace == preferred.colorSpace)
            {
                return format;
            }
        }
    }

    return formats.empty() ? VkSurfaceFormatKHR{} : formats[0];
}

// Vsync: FIFO (always supported). Otherwise mailbox (no tearing, the newest frame wins) or immediate (tearing, like
// DXGI_PRESENT_ALLOW_TEARING), falling back to FIFO.
auto choose_present_mode(const VkPhysicalDevice physical_device, const VkSurfaceKHR surface, const bool vsync)
    -> VkPresentModeKHR
{
    if (vsync)
    {
        return VK_PRESENT_MODE_FIFO_KHR;
    }

    u32 count{0};
    ::vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface, &count, nullptr);
    utl::vector<VkPresentModeKHR> modes(count);
    if (count)
    {
        ::vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface, &count, modes.data());
    }

    constexpr VkPresentModeKHR preferred_modes[]{VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};
    for (const VkPresentModeKHR preferred : preferred_modes)
    {
        for (const VkPresentModeKHR mode : modes)
        {
            if (mode == preferred)
            {
                return mode;
            }
        }
    }

    return VK_PRESENT_MODE_FIFO_KHR;
}

auto create_platform_surface(const VkInstance instance, const platform::NativeWindowHandle &native) -> VkSurfaceKHR
{
    VkSurfaceKHR surface{VK_NULL_HANDLE};
    switch (native.kind)
    {
#if PRIMAL_PLATFORM_LINUX
        case platform::NativeWindowHandle::Kind::x11:
        {
            VkXlibSurfaceCreateInfoKHR info{.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR};
            info.dpy = static_cast<Display *>(native.display);
            info.window = static_cast<Window>(native.window);
            const auto create{reinterpret_cast<PFN_vkCreateXlibSurfaceKHR>(::vkCreateXlibSurfaceKHR)};
            if (create)
            {
                VK_CALL(create(instance, &info, nullptr, &surface));
            }
        }
        break;
        case platform::NativeWindowHandle::Kind::wayland:
        {
            VkWaylandSurfaceCreateInfoKHR info{.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR};
            info.display = static_cast<wl_display *>(native.display);
            info.surface = reinterpret_cast<wl_surface *>(native.window);
            const auto create{reinterpret_cast<PFN_vkCreateWaylandSurfaceKHR>(::vkCreateWaylandSurfaceKHR)};
            if (create)
            {
                VK_CALL(create(instance, &info, nullptr, &surface));
            }
        }
        break;
#elif PRIMAL_PLATFORM_WINDOWS
        case platform::NativeWindowHandle::Kind::win32:
        {
            VkWin32SurfaceCreateInfoKHR info{.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
            info.hinstance = static_cast<HINSTANCE>(native.display);
            info.hwnd = reinterpret_cast<HWND>(native.window);
            const auto create{reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(::vkCreateWin32SurfaceKHR)};
            if (create)
            {
                VK_CALL(create(instance, &info, nullptr, &surface));
            }
        }
        break;
#endif
        default:
            log::error(log::Category::vulkan, "Unsupported native window kind {}", std::to_underlying(native.kind));
            break;
    }

    return surface;
}

}

auto VulkanSurface::create_offscreen_texture() -> bool
{
    assert(_is_offscreen);
    VkImageCreateInfo image_info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = _format;
    image_info.extent = {.width = _extent.width, .height = _extent.height, .depth = 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    const VulkanTextureInitInfo texture_info{.image_info = &image_info};
    _offscreen = VulkanRenderTexture{texture_info};
    if (!_offscreen.image())
    {
        log::error(
            log::Category::vulkan,
            "The offscreen surface's texture ({}x{}) could not be created.",
            _extent.width,
            _extent.height);
        return false;
    }
    vkx::set_name(_offscreen.image(), "Offscreen Surface");

    // The texture is cleared before anything samples it: a UI may show the surface before it renders. The loader has
    // no vkCmdClearColorImage, so the clear is a one-shot dynamic-rendering scope.
    upload::VulkanUploadContext context{4};
    if (!context.is_valid())
    {
        log::error(log::Category::vulkan, "The offscreen surface's clear could not be recorded.");
        _offscreen.release();
        return false;
    }
    const VkCommandBuffer cmd{context.command_buffer()};
    vkx::transition_image(
        cmd,
        _offscreen.image(),
        VK_IMAGE_ASPECT_COLOR_BIT,
        vkx::resource_states.undefined,
        vkx::resource_states.render_target);

    VkClearValue clear_value{};
    clear_value.color = VkClearColorValue{{0.f, 0.f, 0.f, 0.f}};
    VkRenderingAttachmentInfo color_attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color_attachment.imageView = _offscreen.rtv(0);
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attachment.clearValue = clear_value;

    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {.offset = {.x = 0, .y = 0}, .extent = _extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color_attachment;
    ::vkCmdBeginRendering(cmd, &rendering);
    ::vkCmdEndRendering(cmd);

    vkx::transition_image(
        cmd,
        _offscreen.image(),
        VK_IMAGE_ASPECT_COLOR_BIT,
        vkx::resource_states.render_target,
        vkx::resource_states.pixel_shader_resource);
    context.end_upload();
    return true;
}

auto VulkanSurface::resize_offscreen(const u32 width, const u32 height) -> void
{
    assert(_is_offscreen);
    const VkExtent2D extent{.width = std::max(width, 1u), .height = std::max(height, 1u)};
    if (extent.width == _extent.width && extent.height == _extent.height)
    {
        return;
    }
    _extent = extent;
    _offscreen.release();
    create_offscreen_texture();
}

auto VulkanSurface::create_image_acquired_semaphores() -> bool
{
    const VkSemaphoreCreateInfo semaphore_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        if (::vkCreateSemaphore(_device, &semaphore_info, nullptr, &_image_acquired[i]) != VK_SUCCESS)
        {
            log::error(
                log::Category::vulkan,
                "The acquire semaphore of window {} could not be made.",
                static_cast<id::id_type>(_window.get_id()));
            _image_acquired[i] = VK_NULL_HANDLE;
            return false;
        }
    }
    return true;
}

auto VulkanSurface::reset_present_semaphore(const u32 index) -> void
{
    if (index >= _present_semaphores.size() || _device == VK_NULL_HANDLE)
    {
        return;
    }
    ::vkDestroySemaphore(_device, _present_semaphores[index], nullptr);

    const VkSemaphoreCreateInfo semaphore_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore semaphore{VK_NULL_HANDLE};
    if (::vkCreateSemaphore(_device, &semaphore_info, nullptr, &semaphore) != VK_SUCCESS)
    {
        log::error(
            log::Category::vulkan,
            "The present semaphore of window {} could not be made again.",
            static_cast<id::id_type>(_window.get_id()));
        semaphore = VK_NULL_HANDLE;
    }
    _present_semaphores[index] = semaphore;
}

auto VulkanSurface::create(const SurfaceCreateInfo &info) -> bool
{
    _device = info.device;
    if (_is_offscreen)
    {
        if (!create_offscreen_texture())
        {
            return false;
        }
        // The surface's culler: the tiled light culling is per surface, because it depends on the surface's camera
        // and size.
        _light_culling_id = delight::add_culler();
        return true;
    }

    // The surface functions come with the VK_KHR_surface extension, which the instance must have.
    if (::vkGetPhysicalDeviceSurfaceSupportKHR == nullptr || ::vkGetPhysicalDeviceSurfaceCapabilitiesKHR == nullptr ||
        ::vkGetPhysicalDeviceSurfaceFormatsKHR == nullptr || ::vkGetPhysicalDeviceSurfacePresentModesKHR == nullptr ||
        ::vkDestroySurfaceKHR == nullptr)
    {
        log::error(log::Category::vulkan, "The Vulkan instance has no surface functions.");
        return false;
    }

    _instance = info.instance;
    _surface = create_platform_surface(info.instance, *_window.handle());
    if (_surface == VK_NULL_HANDLE)
    {
        log::error(
            log::Category::vulkan,
            "The Vulkan surface of window {} could not be created.",
            static_cast<id::id_type>(_window.get_id()));
        return false;
    }
    // The platform stops painting the window's background when a graphics surface presents to it.
    _window.set_has_graphics_surface(true);

    // The queue family must be able to present to this surface.
    VkBool32 present_supported{VK_FALSE};
    VK_CALL(
        ::vkGetPhysicalDeviceSurfaceSupportKHR(info.physical_device, info.queue_family, _surface, &present_supported));
    if (present_supported != VK_TRUE)
    {
        log::error(
            log::Category::vulkan,
            "The Vulkan queue family {} of window {} cannot present to its surface.",
            info.queue_family,
            static_cast<id::id_type>(_window.get_id()));
        return false;
    }

    // The semaphores the image acquisitions are signalled with: one per frame index.
    if (!create_image_acquired_semaphores())
    {
        return false;
    }

    if (!create_swapchain(info))
    {
        return false;
    }

    // The surface's culler: the tiled light culling is per surface, because it depends on the surface's camera and
    // size.
    _light_culling_id = delight::add_culler();

    return true;
}

auto VulkanSurface::resize(const SurfaceCreateInfo &info) -> bool
{
    if (_create_failures >= max_create_failures)
    {
        // The window has been refused too many times in a row; the error was logged then.
        return false;
    }

    if (!create_swapchain(info))
    {
        ++_create_failures;
        if (_create_failures == max_create_failures)
        {
            log::error(
                log::Category::vulkan,
                "The swapchain of window {} could not be created {} times in a row. It is not retried again.",
                static_cast<id::id_type>(_window.get_id()),
                _create_failures);
        }
        return false;
    }

    _create_failures = 0;
    return true;
}

auto VulkanSurface::recreate_surface(const SurfaceCreateInfo &info) -> bool
{
    // The window is still there; only the Vulkan surface was lost (the compositor replaced it).
    release_swapchain();
    if (_surface != VK_NULL_HANDLE)
    {
        ::vkDestroySurfaceKHR(_instance, _surface, nullptr);
        _surface = VK_NULL_HANDLE;
    }

    _create_failures = 0;
    _surface = create_platform_surface(info.instance, *_window.handle());
    if (_surface == VK_NULL_HANDLE)
    {
        log::error(
            log::Category::vulkan,
            "The Vulkan surface of window {} could not be recreated.",
            static_cast<id::id_type>(_window.get_id()));
        return false;
    }
    _window.set_has_graphics_surface(true);

    return create_swapchain(info);
}

auto VulkanSurface::needs_resize(const bool vsync) const -> bool
{
    if (_is_offscreen)
    {
        return false;
    }
    // The requested extent, not the clamped one: a window system that fixes the size would otherwise be resized
    // every frame.
    return _out_of_date || _vsync != vsync || _window.width() != _requested_extent.width ||
           _window.height() != _requested_extent.height;
}

auto VulkanSurface::acquire_next_image(const VkSemaphore semaphore, u32 &image_index) -> bool
{
    if (_swapchain == VK_NULL_HANDLE)
    {
        return false;
    }

    const VkResult result{
        ::vkAcquireNextImageKHR(_device, _swapchain, UINT64_MAX, semaphore, VK_NULL_HANDLE, &image_index)};
    if (result == VK_ERROR_OUT_OF_DATE_KHR)
    {
        _out_of_date = true;
        return false;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
    {
        if (result == VK_ERROR_SURFACE_LOST_KHR)
        {
            // The compositor replaced the window's surface: the whole VkSurfaceKHR has to be made again.
            _surface_lost = true;
            log::error(
                log::Category::vulkan,
                "The Vulkan surface of window {} was lost.",
                static_cast<id::id_type>(_window.get_id()));
        }
        else if (result == VK_ERROR_DEVICE_LOST)
        {
            log::error(log::Category::vulkan, "The Vulkan device was lost while acquiring an image.");
        }
        else
        {
            log::error(
                log::Category::vulkan,
                "vkAcquireNextImageKHR of window {} failed with {}.",
                static_cast<id::id_type>(_window.get_id()),
                vk_result_name(result));
        }
        return false;
    }
    if (result == VK_SUBOPTIMAL_KHR)
    {
        _out_of_date = true;
    }
    return true;
}

auto VulkanSurface::present_result(const VkResult result) -> void
{
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
    {
        _out_of_date = true;
    }
    else if (result == VK_ERROR_SURFACE_LOST_KHR)
    {
        _surface_lost = true;
        log::error(
            log::Category::vulkan,
            "The Vulkan surface of window {} was lost.",
            static_cast<id::id_type>(_window.get_id()));
    }
    else if (result == VK_ERROR_DEVICE_LOST)
    {
        log::error(log::Category::vulkan, "The Vulkan device was lost while presenting.");
    }
    else if (result != VK_SUCCESS)
    {
        log::error(
            log::Category::vulkan,
            "vkQueuePresentKHR of window {} failed with {}.",
            static_cast<id::id_type>(_window.get_id()),
            vk_result_name(result));
    }
}

auto VulkanSurface::release() -> void
{
    release_swapchain();
    _offscreen.release();

    // The surface's culler goes with it.
    if (id::is_valid(_light_culling_id))
    {
        delight::remove_culler(_light_culling_id);
        _light_culling_id = id::invalid_id;
    }

    // The present semaphores belong to the surface, not to a swapchain generation: a present that is still pending
    // in the presentation engine holds the semaphore it waits for, and the spec lets the engine consume it at any
    // time after vkQueuePresentKHR returned. They are destroyed with the surface.
    for (const VkSemaphore semaphore : _present_semaphores)
    {
        ::vkDestroySemaphore(_device, semaphore, nullptr);
    }
    _present_semaphores.clear();

    for (VkSemaphore &semaphore : _image_acquired)
    {
        ::vkDestroySemaphore(_device, semaphore, nullptr);
        semaphore = VK_NULL_HANDLE;
    }

    if (_surface != VK_NULL_HANDLE)
    {
        ::vkDestroySurfaceKHR(_instance, _surface, nullptr);
        _surface = VK_NULL_HANDLE;
        _window.set_has_graphics_surface(false);
    }
}

auto VulkanSurface::release_swapchain() -> void
{
    for (const VkImageView view : _image_views)
    {
        ::vkDestroyImageView(_device, view, nullptr);
    }
    _image_views.clear();

    _images.clear();

    if (_swapchain != VK_NULL_HANDLE)
    {
        ::vkDestroySwapchainKHR(_device, _swapchain, nullptr);
        _swapchain = VK_NULL_HANDLE;
    }
}

auto VulkanSurface::create_swapchain(const SurfaceCreateInfo &info) -> bool
{
    VkSurfaceCapabilitiesKHR capabilities{};
    if (::vkGetPhysicalDeviceSurfaceCapabilitiesKHR(info.physical_device, _surface, &capabilities) != VK_SUCCESS)
    {
        // Not a minimized window: the driver could not tell. The old swapchain is kept.
        log::error(
            log::Category::vulkan,
            "vkGetPhysicalDeviceSurfaceCapabilitiesKHR of window {} failed.",
            static_cast<id::id_type>(_window.get_id()));
        _out_of_date = true;
        return false;
    }

    // The extent the window system wants. Wayland reports 0xFFFFFFFF (the window decides the size), so the window's
    // size is used then.
    VkExtent2D extent{capabilities.currentExtent};
    if (extent.width == UINT32_MAX || extent.height == UINT32_MAX)
    {
        extent.width = _window.width();
        extent.height = _window.height();
    }
    _requested_extent = extent;

    if (extent.width == 0 || extent.height == 0)
    {
        // A minimized window: there is nothing to render to, and the old swapchain is kept. The check is on the
        // requested extent: the clamp below would turn a zero into the smallest size the driver allows.
        log::debug(
            log::Category::vulkan,
            "The window {} is minimized: nothing is rendered to it.",
            static_cast<id::id_type>(_window.get_id()));
        return false;
    }

    extent.width = std::clamp(extent.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
    extent.height = std::clamp(extent.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);

    const VkSurfaceFormatKHR format{choose_surface_format(info.physical_device, _surface)};
    if (format.format == VK_FORMAT_UNDEFINED)
    {
        log::error(log::Category::vulkan, "The window system offers no surface format.");
        _out_of_date = true;
        return false;
    }
    const VkPresentModeKHR present_mode{choose_present_mode(info.physical_device, _surface, info.vsync)};

    // The driver may ask for more images than the engine wants, and may allow more than it asks for. A
    // maxImageCount of 0 means there is no limit.
    const u32 device_max_image_count{
        capabilities.maxImageCount == 0 ? max_image_count : std::min(capabilities.maxImageCount, max_image_count)};
    const u32 image_count{std::max(capabilities.minImageCount, std::min(desired_image_count, device_max_image_count))};

    VkSwapchainCreateInfoKHR swapchain_info{.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    swapchain_info.surface = _surface;
    swapchain_info.minImageCount = image_count;
    swapchain_info.imageFormat = format.format;
    swapchain_info.imageColorSpace = format.colorSpace;
    swapchain_info.imageExtent = extent;
    swapchain_info.imageArrayLayers = 1;
    swapchain_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swapchain_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swapchain_info.preTransform = capabilities.currentTransform;
    swapchain_info.compositeAlpha = (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0
                                        ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                        : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    swapchain_info.presentMode = present_mode;
    swapchain_info.clipped = VK_TRUE;
    swapchain_info.oldSwapchain = _swapchain;

    VkSwapchainKHR swapchain{VK_NULL_HANDLE};
    const VkResult create_result{::vkCreateSwapchainKHR(info.device, &swapchain_info, nullptr, &swapchain)};
    if (create_result != VK_SUCCESS)
    {
        log::error(
            log::Category::vulkan,
            "vkCreateSwapchainKHR of window {} failed with {}.",
            static_cast<id::id_type>(_window.get_id()),
            vk_result_name(create_result));
        _out_of_date = true;
        return false;
    }

    u32 image_count_created{0};
    if (::vkGetSwapchainImagesKHR(info.device, swapchain, &image_count_created, nullptr) != VK_SUCCESS ||
        !image_count_created)
    {
        log::error(
            log::Category::vulkan,
            "The swapchain of window {} has no images.",
            static_cast<id::id_type>(_window.get_id()));
        ::vkDestroySwapchainKHR(info.device, swapchain, nullptr);
        _out_of_date = true;
        return false;
    }

    utl::vector<VkImage> images(image_count_created);
    if (::vkGetSwapchainImagesKHR(info.device, swapchain, &image_count_created, images.data()) != VK_SUCCESS)
    {
        log::error(
            log::Category::vulkan,
            "The swapchain images of window {} could not be read.",
            static_cast<id::id_type>(_window.get_id()));
        ::vkDestroySwapchainKHR(info.device, swapchain, nullptr);
        return false;
    }

    utl::vector<VkImageView> new_views;
    for (const VkImage image : images)
    {
        VkImageViewCreateInfo view_info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view_info.image = image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = format.format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = 1;

        VkImageView view{VK_NULL_HANDLE};
        if (::vkCreateImageView(info.device, &view_info, nullptr, &view) != VK_SUCCESS)
        {
            log::error(
                log::Category::vulkan,
                "An image view of window {} could not be created.",
                static_cast<id::id_type>(_window.get_id()));
            for (const VkImageView created : new_views)
            {
                ::vkDestroyImageView(info.device, created, nullptr);
            }
            ::vkDestroySwapchainKHR(info.device, swapchain, nullptr);
            return false;
        }
        new_views.push_back(view);
    }

    // The present semaphores are the surface's: they are reused by the later generations, and only the missing ones
    // are made. The semaphore of an image is signalled by the submit and consumed by the present of that image; the
    // window system does not hand the image out again before that present is done.
    while (_present_semaphores.size() < image_count_created)
    {
        const VkSemaphoreCreateInfo semaphore_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore semaphore{VK_NULL_HANDLE};
        if (::vkCreateSemaphore(info.device, &semaphore_info, nullptr, &semaphore) != VK_SUCCESS)
        {
            log::error(
                log::Category::vulkan,
                "A present semaphore of window {} could not be created.",
                static_cast<id::id_type>(_window.get_id()));
            for (const VkImageView created : new_views)
            {
                ::vkDestroyImageView(info.device, created, nullptr);
            }
            ::vkDestroySwapchainKHR(info.device, swapchain, nullptr);
            return false;
        }
        _present_semaphores.push_back(semaphore);
    }

    // The old swapchain's images are handed over to the new one.
    release_swapchain();
    _swapchain = swapchain;
    _format = format.format;
    _extent = extent;
    _vsync = info.vsync;
    _out_of_date = false;
    _surface_lost = false;

    for (const VkImage image : images)
    {
        _images.push_back(image);
    }
    for (const VkImageView view : new_views)
    {
        _image_views.push_back(view);
    }

    log::info(
        log::Category::vulkan,
        "Swapchain created for window {}: {}x{}, {} images, format {}, present mode {}",
        static_cast<id::id_type>(_window.get_id()),
        extent.width,
        extent.height,
        image_count_created,
        static_cast<s32>(format.format),
        static_cast<s32>(present_mode));

    return true;
}

}
