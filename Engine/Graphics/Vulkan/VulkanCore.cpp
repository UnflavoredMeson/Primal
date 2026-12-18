// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanCore.h"

#include "Graphics/FrameTimings.h"
#include "Graphics/Lights.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "Graphics/Vulkan/VulkanContent.h"
#include "Graphics/Vulkan/VulkanGPass.h"
#include "Graphics/Vulkan/VulkanLight.h"
#include "Graphics/Vulkan/VulkanLightCulling.h"
#include "Graphics/Vulkan/VulkanMemoryAllocator.h"
#include "Graphics/Vulkan/VulkanPostProcess.h"
#include "Graphics/Vulkan/VulkanShaders.h"
#include "Graphics/Vulkan/VulkanUpload.h"
#include "Utilities/FreeList.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>

import primal.jobs;

namespace primal::graphics::vulkan::core
{
namespace
{

constexpr const char *validation_layer_name{"VK_LAYER_KHRONOS_validation"};

// The instance, the device and the queue.
VkInstance instance{VK_NULL_HANDLE};
VkPhysicalDevice physical_device_handle{VK_NULL_HANDLE};
VkDevice device_handle{VK_NULL_HANDLE};
VkQueue queue{VK_NULL_HANDLE};
u32 graphics_queue_family{0};

// The debug messenger. The counters live in the shared graphics module (graphics::report_validation_message).
VkDebugUtilsMessengerEXT messenger{VK_NULL_HANDLE};
bool validation_enabled{false};

// One frame's resources. The timeline semaphore is the fence: the submit signals it with the frame's value.
struct VulkanFrame
{
    VkCommandPool pool{VK_NULL_HANDLE};
    VkCommandBuffer buffer{VK_NULL_HANDLE};
    VkSemaphore timeline{VK_NULL_HANDLE};
    u64 fence_value{0};
};

VulkanFrame frames[frame_buffer_count];
// The frame in flight. It is atomic: the content is loaded from several threads, and they release resources
// into the frame's bucket.
std::atomic<u32> frame_index{0};

// The command pools of the threads that record the secondary command buffers: one pool per thread and per frame, so
// the threads never touch the same pool and a frame's pools are reset when its fence was waited for.
struct ThreadCommandPools
{
    std::array<VkCommandPool, frame_buffer_count> pools{};
    std::array<utl::vector<VkCommandBuffer>, frame_buffer_count> buffers{};
    std::array<u32, frame_buffer_count> used{};
};

utl::vector<std::unique_ptr<ThreadCommandPools>> thread_command_pools;

// The samplers the shaders use: the D3D12 static samplers.
VkSampler static_samplers[static_cast<u32>(vkx::StaticSampler::Type::count)]{VK_NULL_HANDLE};

// The bindless resource heap. The core owns it: the content layer writes the resources into it.
DescriptorHeap srv_heap_instance;

// The alignment a storage buffer's descriptor offset needs.
u32 storage_buffer_alignment{16};

// How many descriptors the device lets one push descriptor set carry.
u32 device_max_push_descriptors{0};

// The resources that are destroyed a few frames later, so a pending frame never reads them.
struct DeferredReleases
{
    utl::vector<VkBuffer> buffers;
    utl::vector<VkImage> images;
    utl::vector<VkImageView> views;
    utl::vector<VkSampler> samplers;
    utl::vector<VkShaderModule> shader_modules;
    utl::vector<VkDescriptorPool> pools;
    utl::vector<VkDescriptorSetLayout> layouts;
    utl::vector<VkPipelineLayout> pipeline_layouts;
    utl::vector<VkPipeline> pipelines;
};

DeferredReleases deferred_releases[frame_buffer_count];
std::mutex deferred_mutex;

// The frames whose heap slots are waiting to be freed.
bool deferred_releases_pending[frame_buffer_count]{};

// The queue is shared: the content is loaded from several threads.
std::mutex queue_mutex;

// The value the next timeline fence is signalled with.
u64 timeline_fence_value{0};

using surface_collection = utl::free_list<VulkanSurface>;
surface_collection surfaces;

// The frames in flight: each has its own constant buffer (the global data, the per-object data and the material data).
ConstantBuffer constant_buffers[frame_buffer_count];

// The room the frame's constant buffer reserves for everything but the render items (the global data, the light
// culling, the post-process).
constexpr u64 other_constant_bytes{256 * 1024};

struct Options
{
    bool enable_vsync{true};
} options;

// The parallel recording: the draws of a surface with many items are recorded in jobs.
// PRIMAL_VULKAN_PARALLEL_RECORDING=0 turns it off (for the measurements).
bool parallel_recording{true};

auto failed_init() -> bool
{
    shutdown();
    return false;
}

auto has_layer(const utl::vector<VkLayerProperties> &layers, const char *const name) -> bool
{
    for (const auto &layer : layers)
    {
        if (std::strcmp(layer.layerName, name) == 0)
        {
            return true;
        }
    }
    return false;
}

auto has_extension(const utl::vector<VkExtensionProperties> &extensions, const char *const name) -> bool
{
    for (const auto &extension : extensions)
    {
        if (std::strcmp(extension.extensionName, name) == 0)
        {
            return true;
        }
    }
    return false;
}

// The validation layer is on in debug builds when it is installed. PRIMAL_VULKAN_VALIDATION=0 turns it off.
auto use_validation() -> bool
{
#ifdef _DEBUG
    constexpr const char *name{"PRIMAL_VULKAN_VALIDATION"};
#ifdef _MSC_VER
    // std::getenv is deprecated by MSVC (C4996).
    char *env{nullptr};
    size_t size{0};
    if (_dupenv_s(&env, &size, name) != 0 || !env)
    {
        return true;
    }
    const bool enabled{std::string_view{env} != "0"};
    std::free(env);
    return enabled;
#else
    const char *const env{std::getenv(name)};
    if (!env)
    {
        return true;
    }
    return std::string_view{env} != "0";
#endif
#else
    return false;
#endif
}

// NOTE: classic return type: a function with a calling convention keeps it.
// NOLINTNEXTLINE(modernize-use-trailing-return-type): calling convention
VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(
    const VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    const VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT *const data,
    void *)
{
    const char *const message{data && data->pMessage ? data->pMessage : ""};
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
    {
        graphics::report_validation_message(true);
        log::error(log::Category::vulkan, "Validation: {}", message);
    }
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
    {
        graphics::report_validation_message(false);
        log::warning(log::Category::vulkan, "Validation: {}", message);
    }
    else
    {
        log::debug(log::Category::vulkan, "Validation: {}", message);
    }
    return VK_FALSE;
}

auto create_instance() -> bool
{
    if (!loader::load_library())
    {
        return false;
    }
    if (!loader::load_global_functions())
    {
        return false;
    }

    u32 loader_version{0};
    if (::vkEnumerateInstanceVersion(&loader_version) != VK_SUCCESS || loader_version < minimum_api_version)
    {
        log::error(
            log::Category::vulkan,
            "The Vulkan loader supports version {}.{}, but the engine needs {}.{}.",
            VK_VERSION_MAJOR(loader_version),
            VK_VERSION_MINOR(loader_version),
            VK_VERSION_MAJOR(minimum_api_version),
            VK_VERSION_MINOR(minimum_api_version));
        return false;
    }

    u32 count{0};
    ::vkEnumerateInstanceLayerProperties(&count, nullptr);
    utl::vector<VkLayerProperties> layers(count);
    if (count)
    {
        ::vkEnumerateInstanceLayerProperties(&count, layers.data());
    }

    ::vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    utl::vector<VkExtensionProperties> extensions(count);
    if (count)
    {
        ::vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
    }

    utl::vector<const char *> enabled_layers;
    utl::vector<const char *> enabled_extensions;
    enabled_extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);

    // The window system: the native handle of each window says which one it uses (see VulkanSurface.cpp).
    u32 window_system_count{0};
#if PRIMAL_PLATFORM_LINUX
    constexpr const char *window_system_extensions[]{"VK_KHR_xlib_surface", "VK_KHR_wayland_surface"};
#else
    constexpr const char *window_system_extensions[]{"VK_KHR_win32_surface"};
#endif
    for (const char *const name : window_system_extensions)
    {
        if (has_extension(extensions, name))
        {
            enabled_extensions.push_back(name);
            ++window_system_count;
        }
    }
    if (!window_system_count)
    {
        log::error(log::Category::vulkan, "The Vulkan loader offers no window system surface extension.");
        return false;
    }

    // The extra swapchain color spaces (FP16 scRGB, the D3D12 back buffer). Optional. The loader's instance
    // extension list is the source of truth: the extension is only enabled when the loader reports it here.
    if (has_extension(extensions, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME))
    {
        enabled_extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    }

    const bool validation{use_validation() && has_layer(layers, validation_layer_name)};
    const bool debug_utils{has_extension(extensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)};
    // VK_EXT_layer_settings is implemented by the validation layer, so it is looked up with the layer's extensions.
    bool layer_settings{false};
    if (validation)
    {
        layer_settings = has_extension(extensions, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
        if (!layer_settings)
        {
            u32 layer_extension_count{0};
            ::vkEnumerateInstanceExtensionProperties(validation_layer_name, &layer_extension_count, nullptr);
            utl::vector<VkExtensionProperties> layer_extensions(layer_extension_count);
            if (layer_extension_count)
            {
                ::vkEnumerateInstanceExtensionProperties(
                    validation_layer_name, &layer_extension_count, layer_extensions.data());
            }
            layer_settings = has_extension(layer_extensions, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
        }
    }
    if (validation)
    {
        enabled_layers.push_back(validation_layer_name);
    }
    if (debug_utils)
    {
        enabled_extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    if (use_validation() && !validation)
    {
        log::warning(
            log::Category::vulkan, "The Vulkan validation layer is not available. Install vulkan-validation-layers.");
    }
    if (layer_settings)
    {
        enabled_extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
    }

    VkApplicationInfo app_info{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app_info.pApplicationName = "Primal";
    app_info.pEngineName = "Primal";
    app_info.engineVersion = VK_MAKE_API_VERSION(0, version.major, version.minor, version.revision);
    app_info.apiVersion = minimum_api_version;

    VkInstanceCreateInfo info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app_info;
    info.enabledLayerCount = static_cast<u32>(enabled_layers.size());
    info.ppEnabledLayerNames = enabled_layers.data();
    info.enabledExtensionCount = static_cast<u32>(enabled_extensions.size());
    info.ppEnabledExtensionNames = enabled_extensions.data();

    // The synchronization validation (hazards between commands and submits), the counterpart of the D3D12 debug
    // layer's resource state checks.
    const VkBool32 enable{VK_TRUE};
    const VkLayerSettingEXT settings[]{
        {.pLayerName = validation_layer_name,
         .pSettingName = "validate_sync",
         .type = VK_LAYER_SETTING_TYPE_BOOL32_EXT,
         .valueCount = 1,
         .pValues = &enable},
    };
    VkLayerSettingsCreateInfoEXT settings_info{.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT};
    settings_info.settingCount = static_cast<u32>(std::size(settings));
    settings_info.pSettings = &settings[0];

    // The messages of vkCreateInstance and vkDestroyInstance go to this messenger.
    VkDebugUtilsMessengerCreateInfoEXT messenger_info{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    messenger_info.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messenger_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    messenger_info.pfnUserCallback = debug_callback;

    const void **next{&info.pNext};
    if (validation && debug_utils)
    {
        *next = &messenger_info;
        next = &messenger_info.pNext;
    }
    if (layer_settings)
    {
        *next = &settings_info;
    }

    if (::vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "vkCreateInstance failed.");
        instance = VK_NULL_HANDLE;
        return false;
    }

    if (!loader::load_instance_functions(instance))
    {
        return false;
    }
    loader::load_optional_functions(instance);

    // Without VK_EXT_debug_utils the layer's messages don't reach the callback, so they aren't counted.
    validation_enabled = validation && debug_utils;
    graphics::reset_validation_stats(validation_enabled);
    if (validation)
    {
        log::info(
            log::Category::vulkan,
            "Validation layer enabled{}",
            layer_settings ? " (+ synchronization validation)" : "");
    }

    if (debug_utils)
    {
        loader::load_debug_utils_functions(instance);
        if (validation && ::vkCreateDebugUtilsMessengerEXT != nullptr)
        {
            // The messenger was part of the vkCreateInstance pNext chain, which points at the layer settings.
            messenger_info.pNext = nullptr;
            VK_CALL(::vkCreateDebugUtilsMessengerEXT(instance, &messenger_info, nullptr, &messenger));
        }
    }

    return true;
}

// How good a device is: a discrete GPU beats an integrated one, which beats a virtual one, which beats a CPU.
auto device_score(const VkPhysicalDeviceProperties &properties) -> int
{
    if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
    {
        return 3;
    }
    if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
    {
        return 2;
    }
    if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU)
    {
        return 1;
    }
    return 0;
}

// The features the engine needs. The 1.1, 1.2 and 1.3 features are in their own structs, chained into the features.
// The float16 feature lives in the 1.2 struct: the separate one may not be in the chain next to it. The mutable
// descriptor type feature is an extension's struct, so it hangs off the 1.3 one.
struct DeviceFeatures
{
    VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT mutable_descriptor{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT};
    VkPhysicalDeviceVulkan13Features vulkan13{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &mutable_descriptor};
    VkPhysicalDeviceVulkan12Features vulkan12{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = &vulkan13};
    VkPhysicalDeviceVulkan11Features vulkan11{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
        .pNext = &vulkan12};
    VkPhysicalDeviceFeatures2 features{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &vulkan11};
};

// The features the content path needs: the bindless heap, the 16-bit types the shaders use, the D3D12 buffer layout
// and the BC textures the content tools make. A device without one of them is refused, and the name is in the log.
auto missing_features(const DeviceFeatures &supported) -> utl::vector<const char *>
{
    utl::vector<const char *> missing;
    const auto require = [&missing](const VkBool32 is_supported, const char *const name)
    {
        if (!is_supported)
        {
            missing.push_back(name);
        }
    };

    // Vulkan 1.0
    require(supported.features.features.shaderInt16, "shaderInt16");
    require(supported.features.features.samplerAnisotropy, "samplerAnisotropy");
    require(supported.features.features.textureCompressionBC, "textureCompressionBC");
    // Vulkan 1.1: the 16-bit storage access is turned on when the device has it, but a device without it is not
    // refused: the shaders' 16-bit types are what matters.
    // Vulkan 1.2
    require(supported.vulkan12.timelineSemaphore, "timelineSemaphore");
    require(supported.vulkan12.shaderFloat16, "shaderFloat16");         // the 16-bit types the shaders use
    require(supported.vulkan12.scalarBlockLayout, "scalarBlockLayout"); // the D3D12 buffer layout
    require(supported.vulkan12.descriptorIndexing, "descriptorIndexing");
    require(supported.vulkan12.runtimeDescriptorArray, "runtimeDescriptorArray");
    require(supported.vulkan12.descriptorBindingPartiallyBound, "descriptorBindingPartiallyBound");
    require(supported.vulkan12.descriptorBindingUpdateUnusedWhilePending, "descriptorBindingUpdateUnusedWhilePending");
    require(
        supported.vulkan12.descriptorBindingSampledImageUpdateAfterBind,
        "descriptorBindingSampledImageUpdateAfterBind");
    require(
        supported.vulkan12.descriptorBindingStorageImageUpdateAfterBind,
        "descriptorBindingStorageImageUpdateAfterBind");
    require(
        supported.vulkan12.descriptorBindingStorageBufferUpdateAfterBind,
        "descriptorBindingStorageBufferUpdateAfterBind");
    require(
        supported.vulkan12.descriptorBindingUniformBufferUpdateAfterBind,
        "descriptorBindingUniformBufferUpdateAfterBind");
    require(supported.vulkan12.shaderSampledImageArrayNonUniformIndexing, "shaderSampledImageArrayNonUniformIndexing");
    require(
        supported.vulkan12.shaderStorageBufferArrayNonUniformIndexing, "shaderStorageBufferArrayNonUniformIndexing");
    // Vulkan 1.3
    require(supported.vulkan13.dynamicRendering, "dynamicRendering");
    require(supported.vulkan13.synchronization2, "synchronization2");
    // VK_EXT_mutable_descriptor_type: the bindless heap holds resources of different kinds.
    require(supported.mutable_descriptor.mutableDescriptorType, "mutableDescriptorType");

    return missing;
}

// The features the engine turns on. They are the ones that were checked above. The struct is filled in place: its
// pNext chain points at its own members, so it must not be copied.
auto enable_features(const DeviceFeatures &supported, DeviceFeatures &enabled) -> void
{
    enabled.features.features.shaderInt16 = VK_TRUE;
    enabled.features.features.samplerAnisotropy = VK_TRUE;
    enabled.features.features.textureCompressionBC = VK_TRUE;
    if (supported.vulkan11.storageBuffer16BitAccess == VK_TRUE)
    {
        enabled.vulkan11.storageBuffer16BitAccess = VK_TRUE;
    }
    if (supported.vulkan11.uniformAndStorageBuffer16BitAccess == VK_TRUE)
    {
        enabled.vulkan11.uniformAndStorageBuffer16BitAccess = VK_TRUE;
    }
    enabled.vulkan12.timelineSemaphore = VK_TRUE;
    enabled.vulkan12.shaderFloat16 = VK_TRUE;
    enabled.vulkan12.scalarBlockLayout = VK_TRUE;
    enabled.vulkan12.descriptorIndexing = VK_TRUE;
    enabled.vulkan12.runtimeDescriptorArray = VK_TRUE;
    enabled.vulkan12.descriptorBindingPartiallyBound = VK_TRUE;
    enabled.vulkan12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
    enabled.vulkan12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    enabled.vulkan12.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
    enabled.vulkan12.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
    enabled.vulkan12.descriptorBindingUniformBufferUpdateAfterBind = VK_TRUE;
    enabled.vulkan12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    enabled.vulkan12.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;
    enabled.vulkan13.dynamicRendering = VK_TRUE;
    enabled.vulkan13.synchronization2 = VK_TRUE;
    enabled.mutable_descriptor.mutableDescriptorType = VK_TRUE;
    if (supported.vulkan13.maintenance4 == VK_TRUE)
    {
        enabled.vulkan13.maintenance4 = VK_TRUE;
    }
}

// The tiled light culling's needs: its compute workgroup is the tile (LightCullingTileSize squared threads), the
// shader uses groupshared memory, and its wave operations need the subgroup's arithmetic and clustered operations.
auto supports_light_culling(const VkPhysicalDevice candidate, const VkPhysicalDeviceProperties &properties) -> bool
{
    constexpr u32 culling_invocations{hlsl::LightCullingTileSize * hlsl::LightCullingTileSize};
    // The shader's groupshared memory: the light index list and the light flags, MaxLightsPerGroup words each (the
    // shader's constant is the tile size squared), plus the shared words around them.
    constexpr u32 culling_shared_bytes{2 * hlsl::LightCullingTileSize * hlsl::LightCullingTileSize * sizeof(u32) + 64};

    if (properties.limits.maxComputeWorkGroupInvocations < culling_invocations ||
        properties.limits.maxComputeSharedMemorySize < culling_shared_bytes)
    {
        log::info(
            log::Category::vulkan,
            "{}: the light culling needs {} workgroup invocations and {} bytes of shared memory.",
            properties.deviceName,
            culling_invocations,
            culling_shared_bytes);
        return false;
    }

    VkPhysicalDeviceSubgroupProperties subgroup{};
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    VkPhysicalDeviceProperties2 properties2{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &subgroup};
    ::vkGetPhysicalDeviceProperties2(candidate, &properties2);
    // The wave operations (the tile's depth range) and the first lane of the wave.
    constexpr VkSubgroupFeatureFlags needed{VK_SUBGROUP_FEATURE_ARITHMETIC_BIT | VK_SUBGROUP_FEATURE_CLUSTERED_BIT};
    if ((subgroup.supportedOperations & needed) != needed ||
        (subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) == 0)
    {
        log::info(
            log::Category::vulkan,
            "{}: the light culling needs the subgroup's arithmetic and clustered operations.",
            properties.deviceName);
        return false;
    }

    return true;
}

auto is_device_suitable(const VkPhysicalDevice candidate) -> bool
{
    VkPhysicalDeviceProperties properties{};
    ::vkGetPhysicalDeviceProperties(candidate, &properties);
    if (properties.apiVersion < minimum_api_version)
    {
        log::info(
            log::Category::vulkan,
            "{}: Vulkan {}.{} is too old.",
            properties.deviceName,
            VK_VERSION_MAJOR(properties.apiVersion),
            VK_VERSION_MINOR(properties.apiVersion));
        return false;
    }

    u32 count{0};
    ::vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr);
    utl::vector<VkExtensionProperties> extensions(count);
    if (count)
    {
        ::vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, extensions.data());
    }
    if (!has_extension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
    {
        log::info(log::Category::vulkan, "{}: no swapchain support.", properties.deviceName);
        return false;
    }
    // The root descriptors are pushed and the bindless heap holds resources of different kinds.
    if (!has_extension(extensions, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME))
    {
        log::info(
            log::Category::vulkan, "{}: no {} support.", properties.deviceName, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
        return false;
    }
    if (!has_extension(extensions, VK_EXT_MUTABLE_DESCRIPTOR_TYPE_EXTENSION_NAME))
    {
        log::info(
            log::Category::vulkan,
            "{}: no {} support.",
            properties.deviceName,
            VK_EXT_MUTABLE_DESCRIPTOR_TYPE_EXTENSION_NAME);
        return false;
    }

    DeviceFeatures supported{};
    ::vkGetPhysicalDeviceFeatures2(candidate, &supported.features);
    const utl::vector<const char *> missing{missing_features(supported)};
    if (!missing.empty())
    {
        for (const char *const name : missing)
        {
            log::info(log::Category::vulkan, "{}: no {} feature.", properties.deviceName, name);
        }
        return false;
    }

    if (!supports_light_culling(candidate, properties))
    {
        return false;
    }

    return true;
}

auto find_graphics_queue_family(const VkPhysicalDevice candidate) -> u32
{
    u32 count{0};
    ::vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
    utl::vector<VkQueueFamilyProperties> families(count);
    if (count)
    {
        ::vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());
    }

    for (u32 i{0}; i < count; ++i)
    {
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 &&
            (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0)
        {
            return i;
        }
    }
    return u32_invalid_id;
}

auto create_device() -> bool
{
    u32 count{0};
    ::vkEnumeratePhysicalDevices(instance, &count, nullptr);
    utl::vector<VkPhysicalDevice> devices(count);
    if (!count)
    {
        log::error(log::Category::vulkan, "The Vulkan instance has no physical device.");
        return false;
    }
    ::vkEnumeratePhysicalDevices(instance, &count, devices.data());

    int best_score{-1};
    for (const VkPhysicalDevice candidate : devices)
    {
        if (!is_device_suitable(candidate))
        {
            continue;
        }
        VkPhysicalDeviceProperties properties{};
        ::vkGetPhysicalDeviceProperties(candidate, &properties);
        const int score{device_score(properties)};
        if (score > best_score)
        {
            best_score = score;
            physical_device_handle = candidate;
        }
    }
    if (physical_device_handle == VK_NULL_HANDLE)
    {
        log::error(log::Category::vulkan, "No Vulkan device supports what the engine needs.");
        return false;
    }

    graphics_queue_family = find_graphics_queue_family(physical_device_handle);
    if (graphics_queue_family == u32_invalid_id)
    {
        log::error(log::Category::vulkan, "The Vulkan device has no graphics and compute queue family.");
        return false;
    }

    VkPhysicalDeviceProperties properties{};
    ::vkGetPhysicalDeviceProperties(physical_device_handle, &properties);
    log::info(log::Category::vulkan, "Vulkan device: {}", properties.deviceName);

    // The alignment a storage buffer's descriptor offset needs: the device's limit, but never less than 16.
    storage_buffer_alignment = static_cast<u32>(std::max<u64>(16, properties.limits.minStorageBufferOffsetAlignment));
    // The alignment is rounded up to a power of two: the align helper needs one.
    u32 alignment{16};
    while (alignment < storage_buffer_alignment)
    {
        alignment <<= 1;
    }
    storage_buffer_alignment = alignment;
    // How many descriptors one push descriptor set may carry.
    VkPhysicalDevicePushDescriptorProperties push_properties{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES};
    VkPhysicalDeviceProperties2 properties2{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &push_properties};
    ::vkGetPhysicalDeviceProperties2(physical_device_handle, &properties2);
    device_max_push_descriptors = push_properties.maxPushDescriptors;

    // The extensions the device needs. The suitability check refused a device without them.
    utl::vector<const char *> device_extensions;
    device_extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    device_extensions.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
    device_extensions.push_back(VK_EXT_MUTABLE_DESCRIPTOR_TYPE_EXTENSION_NAME);

    DeviceFeatures supported{};
    ::vkGetPhysicalDeviceFeatures2(physical_device_handle, &supported.features);
    DeviceFeatures enabled{};
    enable_features(supported, enabled);

    // The extensions the backend runs with: the first thing to look at when a device misbehaves.
    std::string extension_names;
    for (const char *const name : device_extensions)
    {
        if (!extension_names.empty())
        {
            extension_names += ", ";
        }
        extension_names += name;
    }
    log::info(log::Category::vulkan, "Vulkan extensions: {}.", extension_names);
    log::info(
        log::Category::vulkan,
        "Vulkan features: descriptor indexing {}, mutable descriptors {}, scalar block layout {}, float16 {}, "
        "push descriptors {}.",
        enabled.vulkan12.descriptorIndexing,
        enabled.mutable_descriptor.mutableDescriptorType,
        enabled.vulkan12.scalarBlockLayout,
        enabled.vulkan12.shaderFloat16,
        device_max_push_descriptors);

    constexpr f32 priority{1.f};
    VkDeviceQueueCreateInfo queue_info{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex = graphics_queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;

    VkDeviceCreateInfo device_info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.pNext = &enabled.features;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    device_info.enabledExtensionCount = static_cast<u32>(device_extensions.size());
    device_info.ppEnabledExtensionNames = device_extensions.data();

    if (::vkCreateDevice(physical_device_handle, &device_info, nullptr, &device_handle) != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "vkCreateDevice failed.");
        device_handle = VK_NULL_HANDLE;
        return false;
    }

    if (!loader::load_device_functions(device_handle))
    {
        return false;
    }
    loader::load_optional_device_functions(device_handle);

    // The swapchain functions come with the VK_KHR_swapchain extension, which the device must have.
    if (::vkCreateSwapchainKHR == nullptr || ::vkDestroySwapchainKHR == nullptr ||
        ::vkGetSwapchainImagesKHR == nullptr || ::vkAcquireNextImageKHR == nullptr || ::vkQueuePresentKHR == nullptr)
    {
        log::error(log::Category::vulkan, "The Vulkan device has no swapchain functions.");
        return false;
    }

    ::vkGetDeviceQueue(device_handle, graphics_queue_family, 0, &queue);

    // The bindless heap: D3D12's shader-visible heap size, pinned. The drivers don't report the descriptor indexing
    // limits, so the layout's support check is the authority: a device that cannot hold that many is refused.
    constexpr u32 heap_capacity{4096};
    if (!srv_heap_instance.initialize(heap_capacity))
    {
        log::error(
            log::Category::vulkan, "The bindless resource heap with {} slots could not be created.", heap_capacity);
        return false;
    }
    log::info(log::Category::vulkan, "The bindless resource heap has {} slots.", heap_capacity);

    return true;
}

auto create_frames() -> bool
{
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        VulkanFrame &frame{frames[i]};

        VkCommandPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool_info.queueFamilyIndex = graphics_queue_family;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        if (::vkCreateCommandPool(device_handle, &pool_info, nullptr, &frame.pool) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkCreateCommandPool failed.");
            return false;
        }

        VkCommandBufferAllocateInfo buffer_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        buffer_info.commandPool = frame.pool;
        buffer_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        buffer_info.commandBufferCount = 1;
        if (::vkAllocateCommandBuffers(device_handle, &buffer_info, &frame.buffer) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkAllocateCommandBuffers failed.");
            return false;
        }

        // The timeline semaphore is the fence: the submit signals it with the frame's value.
        VkSemaphoreTypeCreateInfo type_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type_info.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        type_info.initialValue = 0;

        VkSemaphoreCreateInfo semaphore_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        semaphore_info.pNext = &type_info;
        if (::vkCreateSemaphore(device_handle, &semaphore_info, nullptr, &frame.timeline) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkCreateSemaphore failed.");
            return false;
        }
    }
    return true;
}

auto destroy_frames() -> void
{
    // The frames' constant buffers: they are allocated from the memory module, so they go before it.
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        constant_buffers[i].release();
    }

    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        VulkanFrame &frame{frames[i]};
        if (frame.timeline != VK_NULL_HANDLE)
        {
            ::vkDestroySemaphore(device_handle, frame.timeline, nullptr);
            frame.timeline = VK_NULL_HANDLE;
        }
        if (frame.pool != VK_NULL_HANDLE)
        {
            ::vkDestroyCommandPool(device_handle, frame.pool, nullptr);
            frame.pool = VK_NULL_HANDLE;
        }
        frame.buffer = VK_NULL_HANDLE;
        frame.fence_value = 0;
    }
    frame_index.store(0);
}

auto create_thread_command_pools() -> std::unique_ptr<ThreadCommandPools>
{
    auto pools{std::make_unique<ThreadCommandPools>()};
    VkCommandPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool_info.queueFamilyIndex = graphics_queue_family;
    for (VkCommandPool &pool : pools->pools)
    {
        if (::vkCreateCommandPool(device_handle, &pool_info, nullptr, &pool) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "A thread command pool could not be created.");
            return pools;
        }
    }
    return pools;
}

// After the frame's fence was waited for: its secondary command buffers aren't in use anymore.
auto reset_thread_command_pools(const u32 frame_idx) -> void
{
    for (const std::unique_ptr<ThreadCommandPools> &pools : thread_command_pools)
    {
        if (pools->used[frame_idx])
        {
            VK_CALL(::vkResetCommandPool(device_handle, pools->pools[frame_idx], 0));
            pools->used[frame_idx] = 0;
        }
    }
}

// After the GPU is idle (flush()). Destroying a pool frees its command buffers.
auto release_thread_command_pools() -> void
{
    for (const std::unique_ptr<ThreadCommandPools> &pools : thread_command_pools)
    {
        for (const VkCommandPool pool : pools->pools)
        {
            if (pool)
            {
                ::vkDestroyCommandPool(device_handle, pool, nullptr);
            }
        }
    }
    thread_command_pools.clear();
}

// The samplers the shaders use: the D3D12 static samplers, with the same filtering and the same clamping.
// The frames' constant buffers: the global data, the per-object data and the material data of the frame. They are
// allocated from the memory module, so they are made after it.
auto create_constant_buffers() -> bool
{
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        new (&constant_buffers[i]) ConstantBuffer{ConstantBuffer::get_default_init_info(1024 * 1024)};
        if (!constant_buffers[i].buffer())
        {
            log::error(log::Category::vulkan, "The frame's constant buffer could not be made.");
            return false;
        }
        vkx::set_name(constant_buffers[i].buffer(), "Constant Buffer", i);
    }
    return true;
}

auto create_static_samplers() -> bool
{
    VkPhysicalDeviceProperties properties{};
    ::vkGetPhysicalDeviceProperties(physical_device_handle, &properties);

    for (u32 i{0}; i < static_cast<u32>(vkx::StaticSampler::Type::count); ++i)
    {
        const vkx::StaticSampler::Type type{static_cast<vkx::StaticSampler::Type>(i)};
        VkSamplerCreateInfo info{vkx::sampler_info(type)};
        if (type == vkx::StaticSampler::Type::anisotropic)
        {
            // The device's limit, not the D3D12 preset's 16.
            info.maxAnisotropy = static_cast<f32>(properties.limits.maxSamplerAnisotropy);
        }

        if (::vkCreateSampler(device_handle, &info, nullptr, &static_samplers[i]) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "A Vulkan sampler could not be created.");
            return false;
        }
    }
    return true;
}

auto destroy_static_samplers() -> void
{
    for (VkSampler &sampler : static_samplers)
    {
        if (sampler != VK_NULL_HANDLE)
        {
            ::vkDestroySampler(device_handle, sampler, nullptr);
            sampler = VK_NULL_HANDLE;
        }
    }
}

// Destroys the resources that were released frame_buffer_count frames ago: the GPU is done with them.
auto process_deferred_releases() -> void
{
    DeferredReleases releases;
    {
        const std::scoped_lock lock{deferred_mutex};
        releases = std::move(deferred_releases[frame_index.load()]);
    }

    // The views go before the images they look at, and the set layout before the pool that holds the set.
    for (const VkSampler sampler : releases.samplers)
    {
        ::vkDestroySampler(device_handle, sampler, nullptr);
    }
    for (const VkImageView view : releases.views)
    {
        ::vkDestroyImageView(device_handle, view, nullptr);
    }
    for (const VkImage image : releases.images)
    {
        memory::destroy_image(image);
    }
    for (const VkBuffer buffer : releases.buffers)
    {
        memory::destroy_buffer(buffer);
    }
    for (const VkShaderModule module : releases.shader_modules)
    {
        ::vkDestroyShaderModule(device_handle, module, nullptr);
    }
    // The pool frees the set, so the pool goes before the layout it was made from.
    for (const VkDescriptorPool pool : releases.pools)
    {
        ::vkDestroyDescriptorPool(device_handle, pool, nullptr);
    }
    for (const VkDescriptorSetLayout layout : releases.layouts)
    {
        ::vkDestroyDescriptorSetLayout(device_handle, layout, nullptr);
    }
    for (const VkPipeline pipeline : releases.pipelines)
    {
        ::vkDestroyPipeline(device_handle, pipeline, nullptr);
    }
    for (const VkPipelineLayout layout : releases.pipeline_layouts)
    {
        ::vkDestroyPipelineLayout(device_handle, layout, nullptr);
    }

    // The heap's slots that were freed in the frame this slot was used for are free now.
    {
        const std::scoped_lock lock{deferred_mutex};
        if (deferred_releases_pending[frame_index.load()])
        {
            deferred_releases_pending[frame_index.load()] = false;
            srv_heap_instance.process_deferred_free(frame_index.load());
        }
    }
}

// Destroys every resource that is still waiting. The GPU must be idle: the caller waits for it.
auto release_deferred_releases() -> void
{
    const u32 current{frame_index.load()};
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        frame_index.store(i);
        process_deferred_releases();
    }
    frame_index.store(current);
}

// Waits for the GPU to be done with everything.
auto flush() -> void
{
    if (device_handle != VK_NULL_HANDLE)
    {
        ::vkDeviceWaitIdle(device_handle);
    }
}

auto surface_create_info() -> SurfaceCreateInfo
{
    return SurfaceCreateInfo{
        .instance = instance,
        .physical_device = physical_device_handle,
        .device = device_handle,
        .queue_family = graphics_queue_family,
        .vsync = options.enable_vsync,
    };
}

}

auto initialize() -> bool
{
    parallel_recording = graphics::env_flag("PRIMAL_VULKAN_PARALLEL_RECORDING", true);
    log::info(
        log::Category::vulkan,
        "The parallel recording is {}.",
        parallel_recording ? "on (PRIMAL_VULKAN_PARALLEL_RECORDING=0 turns it off)" : "off");
    if (!create_instance())
    {
        return failed_init();
    }
    if (!create_device())
    {
        return failed_init();
    }
    if (!create_frames())
    {
        return failed_init();
    }
    if (!create_static_samplers())
    {
        return failed_init();
    }
    if (!memory::create_allocator(instance, physical_device_handle, device_handle))
    {
        return failed_init();
    }
    // The frames' constant buffers: they are allocated from the memory module.
    if (!create_constant_buffers())
    {
        return failed_init();
    }
    // The upload path: it must be ready before anything uploads.
    if (!upload::initialize())
    {
        return failed_init();
    }
    // The engine shaders: the SPIR-V of the engine shader pack.
    if (!shaders::initialize())
    {
        return failed_init();
    }
    // The light buffers: the shared light module's data, in the frame's buffers.
    if (!light::initialize())
    {
        return failed_init();
    }
    // The present path: the main buffer into the swapchain image.
    if (!post_process::initialize())
    {
        return failed_init();
    }
    // The gpass: the zero buffer the position-only meshes' element buffer is bound to.
    if (!gpass::initialize())
    {
        return failed_init();
    }
    // The tiled light culling: the compute pipelines that cull the lights against the screen tiles.
    if (!delight::initialize())
    {
        return failed_init();
    }
    return true;
}

auto shutdown() -> void
{
    flush();

    for (u32 i{0}; i < surfaces.capacity(); ++i)
    {
        if (surfaces.contains(i))
        {
            // The surface's gpass: its render targets and their slots in the bindless heap.
            gpass::remove_surface(SurfaceId{i});
            surfaces.remove(i);
        }
    }

    // The content: the meshes and the textures that were not removed are released (the device goes with the
    // backend).
    content::shutdown();

    // The gpass: the render targets that are left (they take slots in the bindless heap).
    gpass::shutdown();

    // The heap: the slots that were freed are given back (the device is idle), and its set and its pool go with
    // the deferred release, before the device does.
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        srv_heap_instance.process_deferred_free(i);
    }
    srv_heap_instance.release();

    // The cached root signatures (the set-0 layouts and the pipeline layouts) go with the deferred release.
    vkx::release_root_signatures();

    // The modules: they give their resources back through the deferred release.
    post_process::shutdown();
    // The light culling: the surfaces' cullers are gone with the surfaces, which were removed above.
    delight::shutdown();
    light::shutdown();
    upload::shutdown();
    shaders::shutdown();
    destroy_static_samplers();
    release_thread_command_pools();
    destroy_frames();

    // The resources that were waiting to be destroyed: the GPU is idle now. The modules and the constant buffers
    // gave theirs back above, so they go with them.
    release_deferred_releases();

    memory::destroy_allocator();

    if (messenger != VK_NULL_HANDLE)
    {
        ::vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
        messenger = VK_NULL_HANDLE;
    }
    if (device_handle != VK_NULL_HANDLE)
    {
        ::vkDestroyDevice(device_handle, nullptr);
        device_handle = VK_NULL_HANDLE;
    }
    if (instance != VK_NULL_HANDLE)
    {
        ::vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
    physical_device_handle = VK_NULL_HANDLE;
    queue = VK_NULL_HANDLE;
}

auto set_option(const RendererOption option, const void *const parameter, [[maybe_unused]] const u32 parameter_size)
    -> void
{
    assert(option < RendererOption::count);
    assert(parameter && parameter_size);

    switch (option)
    {
        case RendererOption::vsync:
        {
            assert(parameter_size == sizeof(bool));
            options.enable_vsync = *static_cast<const bool *>(parameter);
        }
        break;
        default: break;
    }
}

auto get_option(const RendererOption option, void *const parameter, [[maybe_unused]] const u32 parameter_size) -> void
{
    assert(option < RendererOption::count);
    assert(parameter && parameter_size);

    switch (option)
    {
        case RendererOption::vsync:
        {
            assert(parameter_size == sizeof(bool));
            *static_cast<bool *>(parameter) = options.enable_vsync;
        }
        break;
        default: break;
    }
}

auto create_surface(const platform::Window window) -> Surface
{
    const SurfaceId id{surfaces.add(window)};
    if (!surfaces[id].create(surface_create_info()))
    {
        log::error(
            log::Category::vulkan,
            "The Vulkan surface of window {} could not be created.",
            static_cast<id::id_type>(window.get_id()));
        surfaces.remove(id);
        return Surface{};
    }
    return Surface{id};
}

auto remove_surface(const SurfaceId id) -> void
{
    if (!surfaces.contains(id))
    {
        return;
    }
    flush();
    surfaces.remove(id);
}

auto resize_surface(const SurfaceId id, const u32, const u32) -> void
{
    if (!surfaces.contains(id))
    {
        return;
    }
    flush();
    if (!surfaces[id].resize(surface_create_info()))
    {
        log::error(
            log::Category::vulkan, "The swapchain of surface {} could not be resized.", static_cast<id::id_type>(id));
    }
}

auto surface_width(const SurfaceId id) -> u32
{
    return surfaces.contains(id) ? surfaces[id].width() : 0;
}

auto surface_height(const SurfaceId id) -> u32
{
    return surfaces.contains(id) ? surfaces[id].height() : 0;
}

namespace
{

// A surface being rendered in this frame: its surface, its frame info and the image it renders to.
struct SurfaceRecording
{
    VulkanSurface *surface{nullptr};
    VulkanFrameInfo info{};
    // The shared frame info (the scene's render items and their LOD thresholds): the collection reads it.
    FrameInfo shared_info{};
    SurfaceId surface_id{id::invalid_id};
    u32 image_index{0};
    // The surface's jobs in the frame's job list.
    u32 first_job{0};
    u32 job_count{0};
};

// Kept between frames (no allocation).
utl::vector<SurfaceRecording> recordings;

// The frame's info of a surface: the camera, the global shader data and the surface's size.
auto get_vulkan_frame_info(
    const FrameInfo &info,
    const camera::RenderCamera &camera,
    ConstantBuffer &cbuffer,
    const VulkanSurface &surface,
    const SurfaceId surface_id,
    const u32 frame_idx) -> VulkanFrameInfo
{
    hlsl::GlobalShaderData data{};

    math::store(data.View, camera.view());
    math::store(data.Projection, camera.projection());
    math::store(data.InvProjection, camera.inverse_projection());
    math::store(data.ViewProjection, camera.view_projection());
    math::store(data.InvViewProjection, camera.inverse_view_projection());
    math::store(data.CameraPosition, camera.position());
    math::store(data.CameraDirection, camera.direction());
    data.ViewWidth = static_cast<f32>(surface.width());
    data.ViewHeight = static_cast<f32>(surface.height());
    data.NumDirectionalLights = light::non_cullable_light_count(info.light_set_key);
    data.DeltaTime = info.average_frame_time;
    data.AmbientLight = light::ambient_light(info.light_set_key);

    hlsl::GlobalShaderData *const shader_data{cbuffer.allocate<hlsl::GlobalShaderData>()};
    std::memcpy(shader_data, &data, sizeof(hlsl::GlobalShaderData));

    return {
        .info = &info,
        .camera = &camera,
        .global_shader_data = cbuffer.range(shader_data),
        .surface_width = surface.width(),
        .surface_height = surface.height(),
        .surface_id = surface_id,
        .light_culling_id = surface.light_culling_id(),
        .frame_index = frame_idx};
}

// The surface's commands in the frame's command buffer.
auto record_surface(VkCommandBuffer cmd, const SurfaceRecording &recording) -> void
{
    const VulkanSurface &surface{*recording.surface};
    const VulkanFrameInfo &vulkan_info{recording.info};

    vkx::VulkanBarrier barriers{};
    vkx::set_viewport(cmd, vulkan_info.surface_width, vulkan_info.surface_height);

    // Depth prepass
    gpass::add_transitions_for_depth_prepass(barriers, vulkan_info);
    barriers.apply(cmd);
    {
        const vkx::ScopedMarker marker{cmd, "Depth prepass"};
        gpass::depth_prepass(cmd, vulkan_info);
    }

    // Geometry and lighting pass
    gpass::add_transitions_for_gpass(barriers, vulkan_info);
    // The culling samples the depth buffer the prepass wrote: it applies the transitions the gpass added, so the depth
    // buffer is readable when the compute shader samples it. The culling leaves the light grid's transition for the
    // caller, which applies it before the gpass reads the grid.
    {
        const vkx::ScopedMarker marker{cmd, "Light culling"};
        delight::cull_lights(cmd, vulkan_info, barriers);
    }
    barriers.apply(cmd);
    {
        const vkx::ScopedMarker marker{cmd, "GPass"};
        gpass::render(cmd, vulkan_info);
    }

    // Post-process: the main buffer into the swapchain image. The image's old contents are dropped: the pass writes
    // every pixel.
    gpass::add_transitions_for_post_process(barriers, vulkan_info);
    // The swapchain image is acquired at the color attachment output stage (the submit's semaphore wait), so the
    // transition's first scope starts there (D3D12: PRESENT -> RENDER_TARGET).
    constexpr vkx::ResourceState acquired{
        .stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .access = VK_ACCESS_2_NONE,
        .layout = VK_IMAGE_LAYOUT_UNDEFINED};
    barriers.add(
        surface.image(recording.image_index), VK_IMAGE_ASPECT_COLOR_BIT, acquired, vkx::resource_states.render_target);
    barriers.apply(cmd);
    {
        const vkx::ScopedMarker marker{cmd, "Post-process"};
        post_process::record(cmd, vulkan_info, surface.image_view(recording.image_index), surface.format());
    }
    vkx::transition_image(
        cmd,
        surface.image(recording.image_index),
        VK_IMAGE_ASPECT_COLOR_BIT,
        vkx::resource_states.render_target,
        vkx::resource_states.present);
}

} // namespace

auto render_frame(const std::span<const SurfaceFrame> surface_frames) -> void
{
    // The surfaces that need a new surface or a new swapchain (a resized window, an out-of-date swapchain): one
    // flush for all of them.
    bool flushed{false};
    for (const SurfaceFrame &surface_frame : surface_frames)
    {
        VulkanSurface &surface{surfaces[surface_frame.surface.get_id()]};
        if (surface.surface_lost())
        {
            // The compositor replaced the window's surface: the VkSurfaceKHR and the swapchain are made again.
            if (!flushed)
            {
                flush();
                flushed = true;
            }
            surface.recreate_surface(surface_create_info());
            continue;
        }
        if (surface.needs_resize(options.enable_vsync))
        {
            if (!flushed)
            {
                flush();
                flushed = true;
            }
            surface.resize(surface_create_info());
        }
    }

    const u32 frame_idx{frame_index.load()};
    VulkanFrame &frame{frames[frame_idx]};

    // Wait for the GPU to be done with this frame's resources: they are used by the frame that is three frames old.
    if (frame.fence_value > 0)
    {
        VkSemaphoreWaitInfo wait_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
        wait_info.semaphoreCount = 1;
        wait_info.pSemaphores = &frame.timeline;
        wait_info.pValues = &frame.fence_value;
        VK_CALL(::vkWaitSemaphores(device_handle, &wait_info, UINT64_MAX));
    }

    // The resources that were released in the frame this slot was used for are free now.
    process_deferred_releases();

    // The frame's secondary command buffers aren't in use anymore.
    reset_thread_command_pools(frame_idx);

    // The frame's constant buffer.
    ConstantBuffer &cbuffer{constant_buffers[frame_idx]};
    cbuffer.clear();

    // Every surface acquires its image. The ones that cannot (a minimized window, a swapchain that has to be
    // recreated) sit the frame out.
    recordings.clear();
    for (const SurfaceFrame &surface_frame : surface_frames)
    {
        VulkanSurface &surface{surfaces[surface_frame.surface.get_id()]};
        u32 image_index{0};
        if (!surface.acquire_next_image(surface.image_acquired_semaphore(frame_idx), image_index))
        {
            continue;
        }
        SurfaceRecording recording{};
        recording.surface = &surface;
        recording.image_index = image_index;
        recording.surface_id = surface_frame.surface.get_id();
        recording.shared_info = surface_frame.info;
        recordings.push_back(recording);
    }

    if (recordings.empty())
    {
        // A frame with no surface to draw: the phases are reported, so the averages are not diluted.
        graphics::report_frame_timings(0.f, 0.f, 0.f, 0.f, 0);
        return;
    }

    // The surfaces' caches: the collection fills them.
    for (const SurfaceRecording &recording : recordings)
    {
        gpass::add_surface(recording.surface_id);
    }

    // The collection: the surfaces gather their render items' content in jobs.
    const f32 collect_start{now_ms()};
    utl::vector<u64> collected_bytes(recordings.size());
    jobs::parallel_for(
        static_cast<u32>(recordings.size()),
        1,
        [&collected_bytes](const u32 begin, const u32 end)
        {
            for (u32 i{begin}; i < end; ++i)
            {
                collected_bytes[i] = gpass::collect_render_items(recordings[i].shared_info, recordings[i].surface_id);
            }
        });

    // The frame's constant buffer: the surfaces' items and the rest of the frame (the global data, the culling, the
    // post-process).
    u64 constant_bytes{other_constant_bytes};
    for (const u64 bytes : collected_bytes)
    {
        constant_bytes += bytes;
    }
    cbuffer.reserve(constant_bytes);

    // The preparation, one surface after another: the camera, the frame info, the render targets and the frame data.
    u32 render_items{0};
    u32 job_count{0};
    for (u32 i{0}; i < recordings.size(); ++i)
    {
        // The recording carries its own frame: a surface that sat the frame out (a minimized window) shifts the
        // recordings, so the frame's surfaces and the recordings do not line up.
        const FrameInfo &frame_info{recordings[i].shared_info};
        const SurfaceId surface_id{recordings[i].surface_id};
        const VulkanSurface &surface{surfaces[surface_id]};

        camera::RenderCamera frame_camera{
            render::Camera{},
            {.x = 0.f, .y = 0.f, .z = 0.f},
            {.x = 0.f, .y = 0.f, .z = 1.f},
            {.x = 0.f, .y = 1.f, .z = 0.f}};
        if (const std::optional<camera::RenderCamera> found_camera{camera::camera_of(frame_info.camera_entity)})
        {
            frame_camera = *found_camera;
        }

        recordings[i].info = get_vulkan_frame_info(frame_info, frame_camera, cbuffer, surface, surface_id, frame_idx);

        gpass::set_size(recordings[i].info);
        gpass::prepare_render_frame(recordings[i].info);
        render_items += gpass::item_count(recordings[i].info);
        // The culling's buffers are resized before the frame is recorded.
        delight::prepare(recordings[i].info);

        recordings[i].first_job = job_count;
        recordings[i].job_count = gpass::plan_jobs(recordings[i].info);
        job_count += recordings[i].job_count;
    }
    const f32 collect_ms{now_ms() - collect_start};

    // The job pass: every surface's frame data (the objects' and the materials' data) and the recording's batches,
    // in one parallel pass. It is timed on its own: the recording it does belongs to no other phase.
    const f32 jobs_start{now_ms()};
    if (job_count)
    {
        // The jobs that record the batches need a command pool of their own.
        prepare_thread_command_pools();
        jobs::parallel_for(
            job_count,
            1,
            [](const u32 begin, const u32 end)
            {
                u32 r{0};
                for (u32 job{begin}; job < end; ++job)
                {
                    while (job >= recordings[r].first_job + recordings[r].job_count)
                    {
                        ++r;
                    }
                    gpass::run_job(recordings[r].info, job - recordings[r].first_job);
                }
            });
    }

    const f32 jobs_ms{now_ms() - jobs_start};

    // The light buffers: the frame's copy of the light set (the surfaces share it).
    light::update_light_buffers(recordings[0].info);

    VK_CALL(::vkResetCommandPool(device_handle, frame.pool, 0));

    VkCommandBufferBeginInfo begin_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!VK_CALL(::vkBeginCommandBuffer(frame.buffer, &begin_info)))
    {
        log::error(log::Category::vulkan, "The frame's command buffer could not be started.");
        graphics::report_frame_timings(collect_ms, 0.f, 0.f, 0.f, 0);
        return;
    }

    // The surfaces' passes, one surface after another.
    const f32 record_start{now_ms()};
    for (const SurfaceRecording &recording : recordings)
    {
        record_surface(frame.buffer, recording);
    }
    const f32 record_ms{now_ms() - record_start};

    if (!VK_CALL(::vkEndCommandBuffer(frame.buffer)))
    {
        log::error(log::Category::vulkan, "The frame's command buffer could not be finished.");
        graphics::report_frame_timings(collect_ms, jobs_ms, record_ms, 0.f, render_items);
        return;
    }

    // The submit waits for the acquired images and signals the frame's timeline semaphore and the present
    // semaphores of the images.
    utl::vector<VkSemaphore> wait_semaphores;
    utl::vector<VkPipelineStageFlags> wait_stages;
    utl::vector<VkSemaphore> signal_semaphores;
    utl::vector<u64> signal_values;
    wait_semaphores.reserve(recordings.size());
    wait_stages.reserve(recordings.size());
    signal_semaphores.reserve(recordings.size() + 1);
    signal_values.reserve(recordings.size() + 1);

    ++frame.fence_value;
    signal_semaphores.push_back(frame.timeline);
    signal_values.push_back(frame.fence_value);

    for (const SurfaceRecording &recording : recordings)
    {
        wait_semaphores.push_back(recording.surface->image_acquired_semaphore(frame_idx));
        wait_stages.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        signal_semaphores.push_back(recording.surface->present_semaphore(recording.image_index));
        signal_values.push_back(0);
    }

    VkTimelineSemaphoreSubmitInfo timeline_info{.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    timeline_info.signalSemaphoreValueCount = static_cast<u32>(signal_values.size());
    timeline_info.pSignalSemaphoreValues = signal_values.data();

    VkSubmitInfo submit_info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit_info.pNext = &timeline_info;
    submit_info.waitSemaphoreCount = static_cast<u32>(wait_semaphores.size());
    submit_info.pWaitSemaphores = wait_semaphores.data();
    submit_info.pWaitDstStageMask = wait_stages.data();
    submit_info.signalSemaphoreCount = static_cast<u32>(signal_semaphores.size());
    submit_info.pSignalSemaphores = signal_semaphores.data();
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &frame.buffer;

    const f32 submit_start{now_ms()};
    const VkResult submit_result{submit_to_graphics_queue(submit_info)};
    if (submit_result != VK_SUCCESS)
    {
        // The frame's semaphores were not signalled: the presents would wait for them forever, and the next use of
        // this frame slot would wait for a timeline value that never comes. The frame is dropped, and the semaphores
        // that were not consumed are made again: the images' present semaphores (the submit that was to signal them
        // failed) and the surfaces' acquire semaphores (the acquires signalled them, the submit never consumed them).
        log::error(log::Category::vulkan, "vkQueueSubmit failed with {}.", vk_result_name(submit_result));
        --frame.fence_value;
        for (const SurfaceRecording &recording : recordings)
        {
            recording.surface->reset_present_semaphore(recording.image_index);
        }
        graphics::report_frame_timings(collect_ms, jobs_ms, record_ms, 0.f, render_items);
        return;
    }

    // Every surface is presented.
    for (const SurfaceRecording &recording : recordings)
    {
        VulkanSurface &surface{*recording.surface};
        VkPresentInfoKHR present_info{.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        const VkSwapchainKHR swapchain{surface.swapchain()};
        const VkSemaphore present_semaphore{surface.present_semaphore(recording.image_index)};
        present_info.waitSemaphoreCount = 1;
        present_info.pWaitSemaphores = &present_semaphore;
        present_info.swapchainCount = 1;
        present_info.pSwapchains = &swapchain;
        present_info.pImageIndices = &recording.image_index;
        surface.present_result(::vkQueuePresentKHR(queue, &present_info));
    }

    graphics::report_frame_timings(collect_ms, jobs_ms, record_ms, now_ms() - submit_start, render_items);

    // One atomic step: a load and a store would lose an advance if two frames were recorded at once.
    frame_index.store((frame_index.fetch_add(1) + 1) % frame_buffer_count);
}

// The command pools of the threads that record the secondary command buffers:
// - prepare_thread_command_pools(): called by the recording thread before it starts the jobs; creates the pools for
//   the workers and the frame thread.
// - begin_secondary(): called from a job; returns a begun secondary command buffer of the calling thread's pool for
//   the current frame. The caller ends it.
auto prepare_thread_command_pools() -> void
{
    // One slot per worker, and one for a thread that is not a worker (a thread outside the pool).
    const u32 slots{jobs::worker_count() + 1};
    while (thread_command_pools.size() < slots)
    {
        thread_command_pools.emplace_back(create_thread_command_pools());
    }
}

auto begin_secondary(const VkCommandBufferInheritanceInfo &inheritance) -> VkCommandBuffer
{
    const u32 worker{jobs::worker_index()};
    const u32 slot{worker == u32_invalid_id ? jobs::worker_count() : worker};
    if (slot >= thread_command_pools.size())
    {
        log::error(log::Category::vulkan, "A recording job ran without the thread command pools.");
        return VK_NULL_HANDLE;
    }
    ThreadCommandPools &pools{*thread_command_pools[slot]};
    const u32 frame_idx{current_frame_index()};

    utl::vector<VkCommandBuffer> &buffers{pools.buffers[frame_idx]};
    const u32 index{pools.used[frame_idx]++};
    if (index == buffers.size())
    {
        VkCommandBufferAllocateInfo alloc_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc_info.commandPool = pools.pools[frame_idx];
        alloc_info.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
        alloc_info.commandBufferCount = 1;
        VkCommandBuffer cmd{VK_NULL_HANDLE};
        if (::vkAllocateCommandBuffers(device_handle, &alloc_info, &cmd) != VK_SUCCESS || cmd == VK_NULL_HANDLE)
        {
            log::error(log::Category::vulkan, "A secondary command buffer could not be allocated.");
            return VK_NULL_HANDLE;
        }
        buffers.push_back(cmd);
    }

    VkCommandBufferBeginInfo begin_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    begin_info.pInheritanceInfo = &inheritance;
    if (::vkBeginCommandBuffer(buffers[index], &begin_info) != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "A secondary command buffer could not be started.");
        return VK_NULL_HANDLE;
    }
    return buffers[index];
}

// PRIMAL_VULKAN_PARALLEL_RECORDING=0 turns the parallel recording off (for the measurements).
auto parallel_recording_enabled() -> bool
{
    return parallel_recording;
}

auto validation_stats() -> ValidationStats
{
    return graphics::validation_stats();
}

auto device() -> VkDevice
{
    return device_handle;
}

auto physical_device() -> VkPhysicalDevice
{
    return physical_device_handle;
}

auto queue_family() -> u32
{
    return graphics_queue_family;
}

auto srv_heap() -> DescriptorHeap &
{
    return srv_heap_instance;
}

auto static_sampler(const vkx::StaticSampler::Type type) -> VkSampler
{
    assert(type < vkx::StaticSampler::Type::count);
    return static_samplers[static_cast<u32>(type)];
}

auto storage_buffer_offset_alignment() -> u32
{
    return storage_buffer_alignment;
}

auto max_push_descriptors() -> u32
{
    return device_max_push_descriptors;
}

auto reset_timeline_fence_value() -> void
{
    const std::scoped_lock lock{queue_mutex};
    timeline_fence_value = 0;
}

auto cbuffer() -> ConstantBuffer &
{
    return constant_buffers[current_frame_index()];
}

auto current_frame_index() -> u32
{
    return frame_index.load();
}

auto submit_to_graphics_queue(const VkSubmitInfo &info) -> VkResult
{
    const std::scoped_lock lock{queue_mutex};
    return ::vkQueueSubmit(queue, 1, &info, VK_NULL_HANDLE);
}

auto submit_to_graphics_queue(const VkSubmitInfo &info, const VkSemaphore fence, u64 &fence_value) -> VkResult
{
    // The submit's own timeline chain is replaced by this one: a caller with waits of its own needs the other
    // overload.
    assert(!info.pNext);
    const std::scoped_lock lock{queue_mutex};

    // The value is taken here, under the queue's lock: the values follow the submission order.
    fence_value = ++timeline_fence_value;

    VkTimelineSemaphoreSubmitInfo timeline_info{.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    timeline_info.signalSemaphoreValueCount = 1;
    timeline_info.pSignalSemaphoreValues = &fence_value;

    VkSubmitInfo submit{info};
    submit.pNext = &timeline_info;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &fence;

    return ::vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE);
}

auto deferred_release(const VkBuffer buffer) -> void
{
    if (buffer == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].buffers.push_back(buffer);
}

auto deferred_release(const VkImage image) -> void
{
    if (image == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].images.push_back(image);
}

auto deferred_release(const VkImageView view) -> void
{
    if (view == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].views.push_back(view);
}

auto deferred_release(const VkSampler sampler) -> void
{
    if (sampler == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].samplers.push_back(sampler);
}

auto deferred_release(const VkShaderModule module) -> void
{
    if (module == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].shader_modules.push_back(module);
}

auto deferred_release(const VkPipeline pipeline) -> void
{
    if (pipeline == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].pipelines.push_back(pipeline);
}

auto deferred_release(const VkDescriptorPool pool) -> void
{
    if (pool == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].pools.push_back(pool);
}

auto deferred_release(const VkDescriptorSetLayout layout) -> void
{
    if (layout == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].layouts.push_back(layout);
}

auto deferred_release(const VkPipelineLayout layout) -> void
{
    if (layout == VK_NULL_HANDLE)
    {
        return;
    }
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases[frame_index.load()].pipeline_layouts.push_back(layout);
}

auto set_deferred_releases_flag(const u32 frame_idx) -> void
{
    assert(frame_idx < frame_buffer_count);
    const std::scoped_lock lock{deferred_mutex};
    deferred_releases_pending[frame_idx] = true;
}

auto set_name(const VkObjectType type, const u64 object, const std::string &name) -> void
{
    if (::vkSetDebugUtilsObjectNameEXT == nullptr || device_handle == VK_NULL_HANDLE || object == 0)
    {
        return;
    }
    VkDebugUtilsObjectNameInfoEXT info{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = type;
    info.objectHandle = object;
    info.pObjectName = name.c_str();
    ::vkSetDebugUtilsObjectNameEXT(device_handle, &info);
}

auto begin_marker(const VkCommandBuffer cmd, const char *const name) -> void
{
    if (::vkCmdBeginDebugUtilsLabelEXT == nullptr || cmd == VK_NULL_HANDLE)
    {
        return;
    }
    VkDebugUtilsLabelEXT label{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT};
    label.pLabelName = name;
    ::vkCmdBeginDebugUtilsLabelEXT(cmd, &label);
}

auto end_marker(const VkCommandBuffer cmd) -> void
{
    if (::vkCmdEndDebugUtilsLabelEXT == nullptr || cmd == VK_NULL_HANDLE)
    {
        return;
    }
    ::vkCmdEndDebugUtilsLabelEXT(cmd);
}

}
