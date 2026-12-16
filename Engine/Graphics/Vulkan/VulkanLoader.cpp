// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Graphics/Vulkan/VulkanLoader.h"

#include "Common/PlatformDetection.h"
#include "Core/Log.h"

#include <bit>

#if PRIMAL_PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace primal::graphics::vulkan::loader
{
namespace
{

#if PRIMAL_PLATFORM_WINDOWS
constexpr const char *library_name{"vulkan-1.dll"};
#else
constexpr const char *library_name{"libvulkan.so.1"};
#endif

void *library{nullptr};

auto open_library() -> void *
{
#if PRIMAL_PLATFORM_WINDOWS
    return static_cast<void *>(::LoadLibraryW(L"vulkan-1.dll"));
#else
    return ::dlopen(library_name, RTLD_NOW | RTLD_LOCAL);
#endif
}

auto get_instance_proc_addr(void *const handle) -> PFN_vkGetInstanceProcAddr
{
#if PRIMAL_PLATFORM_WINDOWS
    return std::bit_cast<PFN_vkGetInstanceProcAddr>(
        ::GetProcAddress(static_cast<HMODULE>(handle), "vkGetInstanceProcAddr"));
#else
    return reinterpret_cast<PFN_vkGetInstanceProcAddr>(::dlsym(handle, "vkGetInstanceProcAddr"));
#endif
}

auto report_missing_function(const char *const name) -> void
{
    log::error(log::Category::vulkan, "{} could not be loaded from the Vulkan loader or driver.", name);
}

}

auto load_library() -> std::expected<void, LoaderError>
{
    if (library == nullptr)
    {
        library = open_library();
    }
    if (library == nullptr)
    {
#if PRIMAL_PLATFORM_WINDOWS
        log::error(log::Category::vulkan, "{} could not be loaded (Windows error {}).", library_name, ::GetLastError());
#else
        const char *const error{::dlerror()};
        log::error(
            log::Category::vulkan,
            "{} could not be loaded: {}",
            library_name,
            error != nullptr ? error : "unknown error");
#endif
        return std::unexpected(LoaderError::library_not_found);
    }

    ::vkGetInstanceProcAddr = get_instance_proc_addr(library);
    if (::vkGetInstanceProcAddr == nullptr)
    {
        report_missing_function("vkGetInstanceProcAddr");
        return std::unexpected(LoaderError::missing_function);
    }
    return {};
}

auto load_global_functions() -> std::expected<void, LoaderError>
{
    if (::vkGetInstanceProcAddr == nullptr)
    {
        report_missing_function("vkGetInstanceProcAddr");
        return std::unexpected(LoaderError::missing_function);
    }

    bool loaded{true};
#define PRIMAL_VK_LOAD_FUNCTION(type, name)                                                                            \
    ::name = reinterpret_cast<type>(::vkGetInstanceProcAddr(VK_NULL_HANDLE, #name));                                   \
    if (::name == nullptr)                                                                                             \
    {                                                                                                                  \
        report_missing_function(#name);                                                                                \
        loaded = false;                                                                                                \
    }
    FOR_VULKAN_GLOBAL_FUNCTIONS(PRIMAL_VK_LOAD_FUNCTION)
#undef PRIMAL_VK_LOAD_FUNCTION

    if (!loaded)
    {
#define PRIMAL_VK_CLEAR_FUNCTION(type, name) ::name = nullptr;
        FOR_VULKAN_GLOBAL_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
#undef PRIMAL_VK_CLEAR_FUNCTION
        return std::unexpected(LoaderError::missing_function);
    }
    return {};
}

auto load_instance_functions(const VkInstance instance) -> std::expected<void, LoaderError>
{
    if (::vkGetInstanceProcAddr == nullptr)
    {
        report_missing_function("vkGetInstanceProcAddr");
        return std::unexpected(LoaderError::missing_function);
    }

    bool loaded{true};
#define PRIMAL_VK_LOAD_FUNCTION(type, name)                                                                            \
    ::name = reinterpret_cast<type>(::vkGetInstanceProcAddr(instance, #name));                                         \
    if (::name == nullptr)                                                                                             \
    {                                                                                                                  \
        report_missing_function(#name);                                                                                \
        loaded = false;                                                                                                \
    }
    FOR_VULKAN_INSTANCE_FUNCTIONS(PRIMAL_VK_LOAD_FUNCTION)
#undef PRIMAL_VK_LOAD_FUNCTION

    if (!loaded)
    {
        const PFN_vkDestroyInstance destroy_instance{::vkDestroyInstance};
#define PRIMAL_VK_CLEAR_FUNCTION(type, name) ::name = nullptr;
        FOR_VULKAN_INSTANCE_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
#undef PRIMAL_VK_CLEAR_FUNCTION
        // Keep the instance destructor available so callers can clean up the instance they created.
        ::vkDestroyInstance = destroy_instance;
        return std::unexpected{LoaderError::missing_function};
    }
    return {};
}

auto load_device_functions(const VkDevice device) -> std::expected<void, LoaderError>
{
    if (::vkGetDeviceProcAddr == nullptr)
    {
        report_missing_function("vkGetDeviceProcAddr");
        return std::unexpected(LoaderError::missing_function);
    }

    bool loaded{true};
#define PRIMAL_VK_LOAD_FUNCTION(type, name)                                                                            \
    ::name = reinterpret_cast<type>(::vkGetDeviceProcAddr(device, #name));                                             \
    if (::name == nullptr)                                                                                             \
    {                                                                                                                  \
        report_missing_function(#name);                                                                                \
        loaded = false;                                                                                                \
    }
    FOR_VULKAN_DEVICE_FUNCTIONS(PRIMAL_VK_LOAD_FUNCTION)
#undef PRIMAL_VK_LOAD_FUNCTION

    if (!loaded)
    {
        const PFN_vkDestroyDevice destroy_device{::vkDestroyDevice};
#define PRIMAL_VK_CLEAR_FUNCTION(type, name) ::name = nullptr;
        FOR_VULKAN_DEVICE_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
#undef PRIMAL_VK_CLEAR_FUNCTION
        // Keep the device destructor available so callers can clean up the device they created.
        ::vkDestroyDevice = destroy_device;
        return std::unexpected{LoaderError::missing_function};
    }
    return {};
}

auto load_debug_utils_functions(const VkInstance instance) -> void
{
    if (::vkGetInstanceProcAddr == nullptr)
    {
#define PRIMAL_VK_CLEAR_FUNCTION(type, name) ::name = nullptr;
        FOR_VULKAN_DEBUG_UTILS_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
#undef PRIMAL_VK_CLEAR_FUNCTION
        return;
    }

#define PRIMAL_VK_LOAD_FUNCTION(type, name) ::name = reinterpret_cast<type>(::vkGetInstanceProcAddr(instance, #name));
    FOR_VULKAN_DEBUG_UTILS_FUNCTIONS(PRIMAL_VK_LOAD_FUNCTION)
#undef PRIMAL_VK_LOAD_FUNCTION
}

auto load_optional_functions(const VkInstance instance) -> void
{
    if (::vkGetInstanceProcAddr == nullptr)
    {
        return;
    }

#define PRIMAL_VK_LOAD_FUNCTION(type, name) ::name = reinterpret_cast<type>(::vkGetInstanceProcAddr(instance, #name));
    FOR_VULKAN_OPTIONAL_INSTANCE_FUNCTIONS(PRIMAL_VK_LOAD_FUNCTION)
#undef PRIMAL_VK_LOAD_FUNCTION
}

auto load_optional_device_functions(const VkDevice device) -> void
{
    if (::vkGetDeviceProcAddr == nullptr)
    {
        return;
    }

#define PRIMAL_VK_LOAD_FUNCTION(type, name) ::name = reinterpret_cast<type>(::vkGetDeviceProcAddr(device, #name));
    FOR_VULKAN_OPTIONAL_DEVICE_FUNCTIONS(PRIMAL_VK_LOAD_FUNCTION)
#undef PRIMAL_VK_LOAD_FUNCTION
}

auto instance_function(const VkInstance instance, const char *const name) -> PFN_vkVoidFunction
{
    return ::vkGetInstanceProcAddr == nullptr ? nullptr : ::vkGetInstanceProcAddr(instance, name);
}

auto unload_library() -> void
{
#define PRIMAL_VK_CLEAR_FUNCTION(type, name) ::name = nullptr;
    FOR_VULKAN_GLOBAL_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
    FOR_VULKAN_INSTANCE_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
    FOR_VULKAN_OPTIONAL_INSTANCE_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
    FOR_VULKAN_DEBUG_UTILS_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
    FOR_VULKAN_DEVICE_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
    FOR_VULKAN_OPTIONAL_DEVICE_FUNCTIONS(PRIMAL_VK_CLEAR_FUNCTION)
#undef PRIMAL_VK_CLEAR_FUNCTION
    ::vkGetInstanceProcAddr = nullptr;

    // NOTE: the library stays loaded until the process ends. A driver may still be inside it, and the engine's copy
    //       of the loader and ContentTools' copy are separate: closing it here would pull the driver out from under
    //       the other one.
}

}
