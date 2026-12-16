// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "VulkanSurface.h"

#include "Platform/PlatformTypes.h"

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

auto VulkanSurface::create(const SurfaceCreateInfo &info) -> bool
{
    // The surface functions come with the VK_KHR_surface extension, which the instance must have.
    if (::vkGetPhysicalDeviceSurfaceSupportKHR == nullptr || ::vkGetPhysicalDeviceSurfaceCapabilitiesKHR == nullptr ||
        ::vkGetPhysicalDeviceSurfaceFormatsKHR == nullptr || ::vkGetPhysicalDeviceSurfacePresentModesKHR == nullptr ||
        ::vkDestroySurfaceKHR == nullptr)
    {
        log::error(log::Category::vulkan, "The Vulkan instance has no surface functions.");
        return false;
    }

    _instance = info.instance;
    _device = info.device;
    _window.set_has_graphics_surface(true);
    _surface = create_platform_surface(info.instance, *_window.handle());
    if (_surface == VK_NULL_HANDLE)
    {
        log::error(log::Category::vulkan, "The Vulkan surface could not be created");
        return false;
    }

    return create_swapchain(info);
}

auto VulkanSurface::resize(const SurfaceCreateInfo &info) -> bool
{
    return create_swapchain(info);
}

auto VulkanSurface::needs_resize(const bool vsync) const -> bool
{
    return _out_of_date || _vsync != vsync || _window.width() != _extent.width || _window.height() != _extent.height;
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
        log::error(log::Category::vulkan, "vkAcquireNextImageKHR failed with result {}", std::to_underlying(result));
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
    else if (result != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "vkQueuePresentKHR failed with result {}", std::to_underlying(result));
    }
}

auto VulkanSurface::release() -> void
{
    for (const VkImageView view : _image_views)
    {
        ::vkDestroyImageView(_device, view, nullptr);
    }
    _image_views.clear();

    for (const VkSemaphore semaphore : _present_semaphores)
    {
        ::vkDestroySemaphore(_device, semaphore, nullptr);
    }
    _present_semaphores.clear();

    if (_swapchain != VK_NULL_HANDLE)
    {
        ::vkDestroySwapchainKHR(_device, _swapchain, nullptr);
        _swapchain = VK_NULL_HANDLE;
    }
    if (_surface != VK_NULL_HANDLE)
    {
        ::vkDestroySurfaceKHR(_instance, _surface, nullptr);
        _surface = VK_NULL_HANDLE;
        _window.set_has_graphics_surface(false);
    }
}

auto VulkanSurface::create_swapchain(const SurfaceCreateInfo &info) -> bool
{
    VkSurfaceCapabilitiesKHR capabilities{};
    VK_CALL(::vkGetPhysicalDeviceSurfaceCapabilitiesKHR(info.physical_device, _surface, &capabilities));

    // The extent the window system wants. Wayland reports 0xFFFFFFFF (the window decides the size), so the window's
    // size is used then.
    VkExtent2D extent{capabilities.currentExtent};
    if (extent.width == UINT32_MAX || extent.height == UINT32_MAX)
    {
        extent.width = _window.width();
        extent.height = _window.height();
    }
    extent.width = std::clamp(extent.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
    extent.height = std::clamp(extent.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);

    if (extent.width == 0 || extent.height == 0)
    {
        // A minimized window: there is nothing to render to, and the old swapchain is kept.
        return false;
    }

    const VkSurfaceFormatKHR format{choose_surface_format(info.physical_device, _surface)};
    if (format.format == VK_FORMAT_UNDEFINED)
    {
        log::error(log::Category::vulkan, "The window system offers no surface format");
        return false;
    }
    const VkPresentModeKHR present_mode{choose_present_mode(info.physical_device, _surface, info.vsync)};

    u32 image_count{desired_image_count};
    const u32 device_max_image_count{
        capabilities.maxImageCount == 0 ? desired_image_count : std::min(capabilities.maxImageCount, max_image_count)};
    image_count = std::clamp(image_count, capabilities.minImageCount, device_max_image_count);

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
            log::Category::vulkan, "vkCreateSwapchainKHR failed with result {}", std::to_underlying(create_result));
        return false;
    }

    u32 image_count_created{0};
    VK_CALL(::vkGetSwapchainImagesKHR(info.device, swapchain, &image_count_created, nullptr));
    utl::vector<VkImage> images(image_count_created);
    if (image_count_created)
    {
        VK_CALL(::vkGetSwapchainImagesKHR(info.device, swapchain, &image_count_created, images.data()));
    }

    // The old swapchain's images are handed over to the new one.
    for (const VkImageView view : _image_views)
    {
        ::vkDestroyImageView(info.device, view, nullptr);
    }
    _image_views.clear();
    for (const VkSemaphore semaphore : _present_semaphores)
    {
        ::vkDestroySemaphore(info.device, semaphore, nullptr);
    }
    _present_semaphores.clear();
    if (_swapchain != VK_NULL_HANDLE)
    {
        ::vkDestroySwapchainKHR(info.device, _swapchain, nullptr);
    }
    _swapchain = swapchain;
    _format = format.format;
    _extent = extent;
    _vsync = info.vsync;
    _out_of_date = false;

    _images.clear();
    for (const VkImage image : images)
    {
        _images.push_back(image);
    }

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
        VK_CALL(::vkCreateImageView(info.device, &view_info, nullptr, &view));
        _image_views.push_back(view);
    }

    for (u32 i{0}; i < image_count_created; ++i)
    {
        const VkSemaphoreCreateInfo semaphore_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore semaphore{VK_NULL_HANDLE};
        VK_CALL(::vkCreateSemaphore(info.device, &semaphore_info, nullptr, &semaphore));
        _present_semaphores.push_back(semaphore);
    }

    log::info(
        log::Category::vulkan,
        "Swapchain created: {}x{}, {} images, format {}, present mode {}",
        extent.width,
        extent.height,
        image_count_created,
        static_cast<s32>(format.format),
        static_cast<s32>(present_mode));

    return true;
}

}
