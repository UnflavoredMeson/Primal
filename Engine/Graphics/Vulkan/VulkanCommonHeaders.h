// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Core/Log.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Renderer.h"
#include "Graphics/Vulkan/VulkanLoader.h"
#include "Platform/Window.h"

#include <vulkan/vulkan.h>

#include <string_view>

#if defined(_DEBUG) && defined(_MSC_VER)
#include <intrin.h>
#define PRIMAL_VK_DEBUG_BREAK() __debugbreak()
#else
#define PRIMAL_VK_DEBUG_BREAK()
#endif

// The Vulkan version the engine needs. 1.3 brings dynamic rendering, synchronization2 and timeline semaphores, so
// the renderer needs no extensions for them.
inline constexpr u32 minimum_api_version{VK_API_VERSION_1_3};

// The name of a Vulkan result code, for the log messages.
inline auto vk_result_name(const VkResult result) -> std::string_view
{
    switch (result)
    {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_NOT_READY: return "VK_NOT_READY";
        case VK_TIMEOUT: return "VK_TIMEOUT";
        case VK_EVENT_SET: return "VK_EVENT_SET";
        case VK_EVENT_RESET: return "VK_EVENT_RESET";
        case VK_INCOMPLETE: return "VK_INCOMPLETE";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
        case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
        case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
        case VK_ERROR_TOO_MANY_OBJECTS: return "VK_ERROR_TOO_MANY_OBJECTS";
        case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
        case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
        case VK_ERROR_UNKNOWN: return "VK_ERROR_UNKNOWN";
        case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
        case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
        case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
        default: return "an unknown result";
    }
}

// Checks a Vulkan call's result and logs the call when it failed. It is an expression: true when the call
// succeeded, so a caller can check it. A positive result is a success too (VK_SUBOPTIMAL_KHR is one), so a
// call that only warns does not look like a failure.
#define VK_CALL(call)                                                                                                  \
    (                                                                                                                  \
        [&]()                                                                                                          \
        {                                                                                                              \
            const VkResult vk_result{(call)};                                                                          \
            if (vk_result < VK_SUCCESS)                                                                                \
            {                                                                                                          \
                primal::log::error(                                                                                    \
                    primal::log::Category::vulkan, "{} failed with {}", #call, vk_result_name(vk_result));             \
                PRIMAL_VK_DEBUG_BREAK();                                                                               \
            }                                                                                                          \
            return vk_result >= 0;                                                                                     \
        }())
