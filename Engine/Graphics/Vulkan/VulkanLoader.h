// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#ifndef VK_NO_PROTOTYPES
#error "Build Vulkan loader users with VK_NO_PROTOTYPES."
#endif

#include "Common/PrimitiveTypes.h"

#include <vulkan/vulkan.h>

#include <expected>

// The Vulkan functions the engine uses, in three levels. A mandatory list fails the load when a function is missing;
// the optional list holds the window-system surface extensions, of which only one exists per platform, so they are
// loaded separately and null-checked.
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
    DO(PFN_vkGetPhysicalDeviceFeatures, vkGetPhysicalDeviceFeatures)                                                   \
    DO(PFN_vkGetPhysicalDeviceFeatures2, vkGetPhysicalDeviceFeatures2)                                                 \
    DO(PFN_vkGetPhysicalDeviceProperties2, vkGetPhysicalDeviceProperties2)                                             \
    DO(PFN_vkGetPhysicalDeviceQueueFamilyProperties, vkGetPhysicalDeviceQueueFamilyProperties)                         \
    DO(PFN_vkGetPhysicalDeviceMemoryProperties, vkGetPhysicalDeviceMemoryProperties)                                   \
    DO(PFN_vkGetPhysicalDeviceMemoryProperties2, vkGetPhysicalDeviceMemoryProperties2)                                 \
    DO(PFN_vkGetPhysicalDeviceFormatProperties, vkGetPhysicalDeviceFormatProperties)                                   \
    DO(PFN_vkEnumerateDeviceExtensionProperties, vkEnumerateDeviceExtensionProperties)                                 \
    DO(PFN_vkCreateDevice, vkCreateDevice)

// The surface functions. They need the VK_KHR_surface extension, and the window-system ones exist only on their
// platform, so a missing one is not an error. The types of the window-system functions are not known here: the
// pointers are generic and the caller casts them to the type of the function it needs.
#define FOR_VULKAN_OPTIONAL_INSTANCE_FUNCTIONS(DO)                                                                     \
    DO(PFN_vkGetPhysicalDeviceSurfaceSupportKHR, vkGetPhysicalDeviceSurfaceSupportKHR)                                 \
    DO(PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR, vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                       \
    DO(PFN_vkGetPhysicalDeviceSurfaceFormatsKHR, vkGetPhysicalDeviceSurfaceFormatsKHR)                                 \
    DO(PFN_vkGetPhysicalDeviceSurfacePresentModesKHR, vkGetPhysicalDeviceSurfacePresentModesKHR)                       \
    DO(PFN_vkDestroySurfaceKHR, vkDestroySurfaceKHR)                                                                   \
    DO(PFN_vkVoidFunction, vkCreateWin32SurfaceKHR)                                                                    \
    DO(PFN_vkVoidFunction, vkCreateXlibSurfaceKHR)                                                                     \
    DO(PFN_vkVoidFunction, vkCreateWaylandSurfaceKHR)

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
    DO(PFN_vkCreateSemaphore, vkCreateSemaphore)                                                                       \
    DO(PFN_vkDestroySemaphore, vkDestroySemaphore)                                                                     \
    DO(PFN_vkGetSemaphoreCounterValue, vkGetSemaphoreCounterValue)                                                     \
    DO(PFN_vkSignalSemaphore, vkSignalSemaphore)                                                                       \
    DO(PFN_vkWaitSemaphores, vkWaitSemaphores)                                                                         \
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
    DO(PFN_vkCmdBindIndexBuffer, vkCmdBindIndexBuffer)                                                                 \
    DO(PFN_vkCmdDraw, vkCmdDraw)                                                                                       \
    DO(PFN_vkCmdDrawIndexed, vkCmdDrawIndexed)                                                                         \
    DO(PFN_vkCmdPushConstants, vkCmdPushConstants)                                                                     \
    DO(PFN_vkCmdDispatch, vkCmdDispatch)                                                                               \
    DO(PFN_vkCmdBeginRendering, vkCmdBeginRendering)                                                                   \
    DO(PFN_vkCmdEndRendering, vkCmdEndRendering)                                                                       \
    DO(PFN_vkCmdExecuteCommands, vkCmdExecuteCommands)                                                                 \
    DO(PFN_vkCmdSetViewport, vkCmdSetViewport)                                                                         \
    DO(PFN_vkCmdSetScissor, vkCmdSetScissor)                                                                           \
    DO(PFN_vkCmdCopyBuffer, vkCmdCopyBuffer)                                                                           \
    DO(PFN_vkCmdFillBuffer, vkCmdFillBuffer)                                                                           \
    DO(PFN_vkCmdPipelineBarrier2, vkCmdPipelineBarrier2)                                                               \
    DO(PFN_vkCreateDescriptorPool, vkCreateDescriptorPool)                                                             \
    DO(PFN_vkDestroyDescriptorPool, vkDestroyDescriptorPool)                                                           \
    DO(PFN_vkResetDescriptorPool, vkResetDescriptorPool)                                                               \
    DO(PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets)                                                         \
    DO(PFN_vkFreeDescriptorSets, vkFreeDescriptorSets)                                                                 \
    DO(PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets)                                                             \
    DO(PFN_vkGetDescriptorSetLayoutSupport, vkGetDescriptorSetLayoutSupport)                                           \
    DO(PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets)                                                           \
    DO(PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines)                                                       \
    DO(PFN_vkCmdPushDescriptorSetKHR, vkCmdPushDescriptorSetKHR)
// The swapchain functions. They need the VK_KHR_swapchain extension, so a device without it doesn't have them. The
// debug utils functions need the VK_EXT_debug_utils extension, so they are null without it.
#define FOR_VULKAN_OPTIONAL_DEVICE_FUNCTIONS(DO)                                                                       \
    DO(PFN_vkQueuePresentKHR, vkQueuePresentKHR)                                                                       \
    DO(PFN_vkCreateSwapchainKHR, vkCreateSwapchainKHR)                                                                 \
    DO(PFN_vkDestroySwapchainKHR, vkDestroySwapchainKHR)                                                               \
    DO(PFN_vkGetSwapchainImagesKHR, vkGetSwapchainImagesKHR)                                                           \
    DO(PFN_vkAcquireNextImageKHR, vkAcquireNextImageKHR)                                                               \
    DO(PFN_vkSetDebugUtilsObjectNameEXT, vkSetDebugUtilsObjectNameEXT)                                                 \
    DO(PFN_vkCmdBeginDebugUtilsLabelEXT, vkCmdBeginDebugUtilsLabelEXT)                                                 \
    DO(PFN_vkCmdEndDebugUtilsLabelEXT, vkCmdEndDebugUtilsLabelEXT)
// NOLINTEND(cppcoreguidelines-macro-usage)

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
#define PRIMAL_VK_DECLARE_FUNCTION(type, name) inline type name{nullptr};
inline PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr{nullptr};
FOR_VULKAN_GLOBAL_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_INSTANCE_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_OPTIONAL_INSTANCE_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_DEBUG_UTILS_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_DEVICE_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
FOR_VULKAN_OPTIONAL_DEVICE_FUNCTIONS(PRIMAL_VK_DECLARE_FUNCTION)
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
// The optional functions: a missing one is not an error, the pointer stays null.
auto load_optional_functions(VkInstance instance) -> void;
auto load_optional_device_functions(VkDevice device) -> void;
[[nodiscard]] auto instance_function(VkInstance instance, const char *name) -> PFN_vkVoidFunction;
// Clears the function pointers. The library stays loaded: a driver may still be inside it, and another copy of the
// loader (the engine's and ContentTools' own) may still be using it.
auto unload_library() -> void;
}
