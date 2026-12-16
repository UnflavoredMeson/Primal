// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "GpuTestHelpers.h"
#include "Graphics/Vulkan/VulkanLoader.h"

#include <doctest.h>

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

TEST_SUITE_END();
