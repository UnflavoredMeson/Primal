// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Core/Log.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Renderer.h"
#include "Graphics/Vulkan/VulkanLoader.h"
#include "Platform/Window.h"

#include <vulkan/vulkan.h>

// The Vulkan version the engine needs. 1.3 brings dynamic rendering, synchronization2 and timeline semaphores, so
// the renderer needs no extensions for them.
inline constexpr u32 minimum_api_version{VK_API_VERSION_1_3};

// Checks a Vulkan call's result and logs the call when it failed.
#define VK_CALL(call)                                                                                                  \
    {                                                                                                                  \
        const VkResult vk_result{(call)};                                                                              \
        if (vk_result < VK_SUCCESS)                                                                                    \
        {                                                                                                              \
            primal::log::error(                                                                                        \
                primal::log::Category::vulkan, "{} failed with result {}", #call, std::to_underlying(vk_result));      \
        }                                                                                                              \
    }
