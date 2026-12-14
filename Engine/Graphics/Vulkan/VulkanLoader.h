// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#ifndef VK_NO_PROTOTYPES
#error "Build Vulkan loader users with VK_NO_PROTOTYPES."
#endif

#include "Common/PrimitiveTypes.h"

#include <vulkan/vulkan.h>

#include <expected>

// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define FOR_VULKAN_GLOBAL_FUNCTIONS(DO)                                                                                \
    DO(PFN_vkEnumerateInstanceVersion, vkEnumerateInstanceVersion)                                                     \
    DO(PFN_vkEnumerateInstanceLayerProperties, vkEnumerateInstanceLayerProperties)                                     \
    DO(PFN_vkEnumerateInstanceExtensionProperties, vkEnumerateInstanceExtensionProperties)                             \
    DO(PFN_vkCreateInstance, vkCreateInstance)

#define FOR_VULKAN_INSTANCE_FUNCTIONS(DO)                                                                              \
    DO(PFN_vkDestroyInstance, vkDestroyInstance)                                                                       \
    DO(PFN_vkGetDeviceProcAddr, vkGetDeviceProcAddr)                                                                   \
    DO(PFN_vkEnumeratePhysicalDevices, vkEnumeratePhysicalDevices)                                                     \
    DO(PFN_vkGetPhysicalDeviceProperties, vkGetPhysicalDeviceProperties)                                               \
    DO(PFN_vkGetPhysicalDeviceQueueFamilyProperties, vkGetPhysicalDeviceQueueFamilyProperties)                         \
    DO(PFN_vkGetPhysicalDeviceMemoryProperties, vkGetPhysicalDeviceMemoryProperties)                                   \
    DO(PFN_vkGetPhysicalDeviceFormatProperties, vkGetPhysicalDeviceFormatProperties)                                   \
    DO(PFN_vkEnumerateDeviceExtensionProperties, vkEnumerateDeviceExtensionProperties)                                 \
    DO(PFN_vkCreateDevice, vkCreateDevice)

#define FOR_VULKAN_DEBUG_UTILS_FUNCTIONS(DO)                                                                           \
    DO(PFN_vkCreateDebugUtilsMessengerEXT, vkCreateDebugUtilsMessengerEXT)                                             \
    DO(PFN_vkDestroyDebugUtilsMessengerEXT, vkDestroyDebugUtilsMessengerEXT)

#define FOR_VULKAN_DEVICE_FUNCTIONS(DO)                                                                                \
    DO(PFN_vkDestroyDevice, vkDestroyDevice)                                                                           \
    DO(PFN_vkGetDeviceQueue, vkGetDeviceQueue)                                                                         \
    DO(PFN_vkQueueSubmit, vkQueueSubmit)                                                                               \
    DO(PFN_vkQueueWaitIdle, vkQueueWaitIdle)                                                                           \
    DO(PFN_vkDeviceWaitIdle, vkDeviceWaitIdle)                                                                         \
    DO(PFN_vkCreateCommandPool, vkCreateCommandPool)                                                                   \
    DO(PFN_vkDestroyCommandPool, vkDestroyCommandPool)                                                                 \
    DO(PFN_vkResetCommandPool, vkResetCommandPool)                                                                     \
    DO(PFN_vkAllocateCommandBuffers, vkAllocateCommandBuffers)                                                         \
    DO(PFN_vkBeginCommandBuffer, vkBeginCommandBuffer)                                                                 \
    DO(PFN_vkEndCommandBuffer, vkEndCommandBuffer)                                                                     \
    DO(PFN_vkCreateBuffer, vkCreateBuffer)                                                                             \
    DO(PFN_vkDestroyBuffer, vkDestroyBuffer)                                                                           \
    DO(PFN_vkCreateImage, vkCreateImage)                                                                               \
    DO(PFN_vkDestroyImage, vkDestroyImage)                                                                             \
    DO(PFN_vkCreateImageView, vkCreateImageView)                                                                       \
    DO(PFN_vkDestroyImageView, vkDestroyImageView)                                                                     \
    DO(PFN_vkCreateSampler, vkCreateSampler)                                                                           \
    DO(PFN_vkDestroySampler, vkDestroySampler)                                                                         \
    DO(PFN_vkAllocateMemory, vkAllocateMemory)                                                                         \
    DO(PFN_vkFreeMemory, vkFreeMemory)                                                                                 \
    DO(PFN_vkMapMemory, vkMapMemory)                                                                                   \
    DO(PFN_vkBindBufferMemory, vkBindBufferMemory)                                                                     \
    DO(PFN_vkBindImageMemory, vkBindImageMemory)                                                                       \
    DO(PFN_vkGetBufferMemoryRequirements, vkGetBufferMemoryRequirements)                                               \
    DO(PFN_vkGetImageMemoryRequirements, vkGetImageMemoryRequirements)                                                 \
    DO(PFN_vkCreateShaderModule, vkCreateShaderModule)                                                                 \
    DO(PFN_vkDestroyShaderModule, vkDestroyShaderModule)                                                               \
    DO(PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout)                                                   \
    DO(PFN_vkDestroyDescriptorSetLayout, vkDestroyDescriptorSetLayout)                                                 \
    DO(PFN_vkCreatePipelineLayout, vkCreatePipelineLayout)                                                             \
    DO(PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout)                                                           \
    DO(PFN_vkCreateComputePipelines, vkCreateComputePipelines)                                                         \
    DO(PFN_vkDestroyPipeline, vkDestroyPipeline)                                                                       \
    DO(PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier)                                                                 \
    DO(PFN_vkCmdCopyBufferToImage, vkCmdCopyBufferToImage)                                                             \
    DO(PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer)                                                             \
    DO(PFN_vkCmdBindPipeline, vkCmdBindPipeline)                                                                       \
    DO(PFN_vkCmdPushConstants, vkCmdPushConstants)                                                                     \
    DO(PFN_vkCmdPushDescriptorSetKHR, vkCmdPushDescriptorSetKHR)                                                       \
    DO(PFN_vkCmdDispatch, vkCmdDispatch)
// NOLINTEND(cppcoreguidelines-macro-usage)

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
#define PRIMAL_VK_DECLARE_FUNCTION(type, name) inline type name{nullptr};
inline PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr{nullptr};
FOR_VULKAN_GLOBAL_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_INSTANCE_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_DEBUG_UTILS_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_DEVICE_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
#undef PRIMAL_VK_DECLARE_FUNCTION
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

namespace primal::graphics::vulkan::loader
{
enum class LoaderError : u32
{
    library_not_found,
    missing_function,
};

[[nodiscard]] auto load_library() -> std::expected<void, LoaderError>;
[[nodiscard]] auto load_global_functions() -> std::expected<void, LoaderError>;
[[nodiscard]] auto load_instance_functions(VkInstance instance) -> std::expected<void, LoaderError>;
[[nodiscard]] auto load_device_functions(VkDevice device) -> std::expected<void, LoaderError>;
auto load_debug_utils_functions(VkInstance instance) -> void;
[[nodiscard]] auto instance_function(VkInstance instance, const char *name) -> PFN_vkVoidFunction;
auto unload_library() -> void;
}
