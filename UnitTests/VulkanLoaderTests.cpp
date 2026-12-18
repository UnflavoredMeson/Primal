// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "GpuTestHelpers.h"
#include "Graphics/Vulkan/VulkanLoader.h"

#include <doctest.h>

#include <cstring>
#include <vector>

namespace loader = primal::graphics::vulkan::loader;

TEST_SUITE_BEGIN("vulkan loader");

TEST_CASE("the library loads and the global functions resolve [gpu]")
{
    if (!loader::load_library() && gpu_unavailable("The Vulkan loader library could not be loaded"))
    {
        return;
    }

    const auto functions{loader::load_global_functions()};
    if (!functions && gpu_unavailable("The Vulkan global functions could not be loaded"))
    {
        return;
    }
    CHECK(::vkCreateInstance != nullptr);
    CHECK(::vkEnumerateInstanceVersion != nullptr);
}

TEST_CASE("an instance resolves every instance function [gpu]")
{
    if (!loader::load_library() && gpu_unavailable("The Vulkan loader library could not be loaded"))
    {
        return;
    }
    const auto global_functions{loader::load_global_functions()};
    if (!global_functions && gpu_unavailable("The Vulkan global functions could not be loaded"))
    {
        return;
    }

    VkApplicationInfo application_info{};
    application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application_info.pApplicationName = "Primal UnitTests";
    application_info.applicationVersion = 1;
    application_info.pEngineName = "Primal";
    application_info.engineVersion = 1;
    application_info.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &application_info;

    VkInstance instance{VK_NULL_HANDLE};
    if (::vkCreateInstance(&create_info, nullptr, &instance) != VK_SUCCESS &&
        gpu_unavailable("vkCreateInstance could not find a compatible Vulkan driver"))
    {
        return;
    }

    const auto instance_functions{loader::load_instance_functions(instance)};
    if (!instance_functions)
    {
        if (::vkDestroyInstance != nullptr)
        {
            ::vkDestroyInstance(instance, nullptr);
        }
        if (gpu_unavailable("The Vulkan instance functions could not be loaded"))
        {
            return;
        }
    }
    CHECK(::vkCreateDevice != nullptr);
    ::vkDestroyInstance(instance, nullptr);
}

TEST_CASE("the optional functions are missing without their extension [gpu]")
{
    if (!loader::load_library() && gpu_unavailable("The Vulkan loader library could not be loaded"))
    {
        return;
    }
    const auto global_functions{loader::load_global_functions()};
    if (!global_functions && gpu_unavailable("The Vulkan global functions could not be loaded"))
    {
        return;
    }

    VkApplicationInfo application_info{};
    application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application_info.pApplicationName = "Primal UnitTests";
    application_info.pEngineName = "Primal";
    application_info.apiVersion = VK_API_VERSION_1_3;

    // An instance without VK_KHR_surface: the surface functions are the optional ones.
    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &application_info;

    VkInstance instance{VK_NULL_HANDLE};
    if (::vkCreateInstance(&create_info, nullptr, &instance) != VK_SUCCESS &&
        gpu_unavailable("vkCreateInstance could not find a compatible Vulkan driver"))
    {
        return;
    }

    const auto instance_functions{loader::load_instance_functions(instance)};
    if (!instance_functions)
    {
        if (::vkDestroyInstance != nullptr)
        {
            ::vkDestroyInstance(instance, nullptr);
        }
        if (gpu_unavailable("The Vulkan instance functions could not be loaded"))
        {
            return;
        }
    }

    loader::load_optional_functions(instance);
    CHECK(::vkGetPhysicalDeviceSurfaceSupportKHR == nullptr);
    CHECK(::vkGetPhysicalDeviceSurfaceCapabilitiesKHR == nullptr);
    CHECK(::vkCreateXlibSurfaceKHR == nullptr);
    CHECK(::vkCreateWaylandSurfaceKHR == nullptr);

    ::vkDestroyInstance(instance, nullptr);
}

TEST_CASE("the optional functions load with their extension [gpu]")
{
    if (!loader::load_library() && gpu_unavailable("The Vulkan loader library could not be loaded"))
    {
        return;
    }
    const auto global_functions{loader::load_global_functions()};
    if (!global_functions && gpu_unavailable("The Vulkan global functions could not be loaded"))
    {
        return;
    }

    VkApplicationInfo application_info{};
    application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application_info.pApplicationName = "Primal UnitTests";
    application_info.pEngineName = "Primal";
    application_info.apiVersion = VK_API_VERSION_1_3;

    // An instance with VK_KHR_surface: the surface functions are there.
    const char *const enabled_extensions[]{VK_KHR_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &application_info;
    create_info.enabledExtensionCount = 1;
    create_info.ppEnabledExtensionNames = enabled_extensions;

    VkInstance instance{VK_NULL_HANDLE};
    if (::vkCreateInstance(&create_info, nullptr, &instance) != VK_SUCCESS &&
        gpu_unavailable("vkCreateInstance could not find a compatible Vulkan driver"))
    {
        return;
    }

    const auto instance_functions{loader::load_instance_functions(instance)};
    if (!instance_functions)
    {
        if (::vkDestroyInstance != nullptr)
        {
            ::vkDestroyInstance(instance, nullptr);
        }
        if (gpu_unavailable("The Vulkan instance functions could not be loaded"))
        {
            return;
        }
    }

    loader::load_optional_functions(instance);
    CHECK(::vkGetPhysicalDeviceSurfaceSupportKHR != nullptr);
    CHECK(::vkGetPhysicalDeviceSurfaceCapabilitiesKHR != nullptr);
    CHECK(::vkGetPhysicalDeviceSurfaceFormatsKHR != nullptr);
    CHECK(::vkGetPhysicalDeviceSurfacePresentModesKHR != nullptr);
    CHECK(::vkDestroySurfaceKHR != nullptr);

    ::vkDestroyInstance(instance, nullptr);
}

TEST_CASE("a device resolves every device function [gpu]")
{
    if (!loader::load_library() && gpu_unavailable("The Vulkan loader library could not be loaded"))
    {
        return;
    }
    const auto global_functions{loader::load_global_functions()};
    if (!global_functions && gpu_unavailable("The Vulkan global functions could not be loaded"))
    {
        return;
    }

    VkApplicationInfo application_info{};
    application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application_info.pApplicationName = "Primal UnitTests";
    application_info.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &application_info;

    VkInstance instance{VK_NULL_HANDLE};
    if (::vkCreateInstance(&create_info, nullptr, &instance) != VK_SUCCESS &&
        gpu_unavailable("vkCreateInstance could not find a compatible Vulkan driver"))
    {
        return;
    }

    const auto instance_functions{loader::load_instance_functions(instance)};
    if (!instance_functions)
    {
        if (::vkDestroyInstance != nullptr)
        {
            ::vkDestroyInstance(instance, nullptr);
        }
        if (gpu_unavailable("The Vulkan instance functions could not be loaded"))
        {
            return;
        }
    }

    u32 device_count{0};
    ::vkEnumeratePhysicalDevices(instance, &device_count, nullptr);
    std::vector<VkPhysicalDevice> devices(device_count);
    if (device_count)
    {
        ::vkEnumeratePhysicalDevices(instance, &device_count, devices.data());
    }
    REQUIRE(device_count > 0);
    const VkPhysicalDevice physical_device{devices[0]};

    // The root descriptors are pushed, so the device needs the push descriptor extension.
    u32 extension_count{0};
    ::vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &extension_count, nullptr);
    std::vector<VkExtensionProperties> extensions(extension_count);
    if (extension_count)
    {
        ::vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &extension_count, extensions.data());
    }
    bool has_push_descriptor{false};
    for (const VkExtensionProperties &extension : extensions)
    {
        if (std::strcmp(extension.extensionName, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME) == 0)
        {
            has_push_descriptor = true;
        }
    }
    if (!has_push_descriptor)
    {
        ::vkDestroyInstance(instance, nullptr);
        if (gpu_unavailable("The device has no push descriptor support"))
        {
            return;
        }
    }

    u32 family_count{0};
    ::vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    if (family_count)
    {
        ::vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, families.data());
    }
    u32 family{u32_invalid_id};
    for (u32 i{0}; i < family_count; ++i)
    {
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0)
        {
            family = i;
            break;
        }
    }
    REQUIRE(family != u32_invalid_id);

    const f32 priority{1.f};
    VkDeviceQueueCreateInfo queue_info{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex = family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;

    const char *const enabled_extensions[]{VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
    VkDeviceCreateInfo device_info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    if (has_push_descriptor)
    {
        device_info.enabledExtensionCount = 1;
        device_info.ppEnabledExtensionNames = enabled_extensions;
    }

    VkDevice device{VK_NULL_HANDLE};
    if (::vkCreateDevice(physical_device, &device_info, nullptr, &device) != VK_SUCCESS)
    {
        ::vkDestroyInstance(instance, nullptr);
        if (gpu_unavailable("vkCreateDevice could not create a device"))
        {
            return;
        }
    }

    const auto device_functions{loader::load_device_functions(device)};
    CHECK(device_functions.has_value());

    // The content path's functions are in the mandatory list.
    CHECK(::vkCmdCopyBuffer != nullptr);
    CHECK(::vkCmdPipelineBarrier2 != nullptr);
    CHECK(::vkCreateDescriptorPool != nullptr);
    CHECK(::vkAllocateDescriptorSets != nullptr);
    CHECK(::vkUpdateDescriptorSets != nullptr);
    CHECK(::vkGetDescriptorSetLayoutSupport != nullptr);
    CHECK(::vkCmdBindDescriptorSets != nullptr);
    CHECK(::vkCreateGraphicsPipelines != nullptr);
    CHECK(::vkCmdPushDescriptorSetKHR != nullptr);
    // The parallel recording's function: the secondary command buffers are executed with it.
    CHECK(::vkCmdExecuteCommands != nullptr);

    // The optional ones stay null without their extension.
    loader::load_optional_device_functions(device);
    CHECK(::vkQueuePresentKHR == nullptr);
    CHECK(::vkCreateSwapchainKHR == nullptr);
    CHECK(::vkSetDebugUtilsObjectNameEXT == nullptr);

    ::vkDestroyDevice(device, nullptr);
    ::vkDestroyInstance(instance, nullptr);
}

TEST_SUITE_END();
