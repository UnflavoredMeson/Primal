// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanCore.h"

#include "Graphics/Vulkan/VulkanContent.h"
#include "Graphics/Vulkan/VulkanMemoryAllocator.h"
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
    VkSemaphore image_acquired{VK_NULL_HANDLE};
    u64 fence_value{0};
};

VulkanFrame frames[frame_buffer_count];
// The frame in flight. It is atomic: the content is loaded from several threads, and they release resources
// into the frame's bucket.
std::atomic<u32> frame_index{0};
u64 frame_counter{0};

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

struct Options
{
    bool enable_vsync{true};
} options;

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

        const VkSemaphoreCreateInfo binary_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        if (::vkCreateSemaphore(device_handle, &binary_info, nullptr, &frame.image_acquired) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkCreateSemaphore failed.");
            return false;
        }
    }
    return true;
}

auto destroy_frames() -> void
{
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        VulkanFrame &frame{frames[i]};
        if (frame.image_acquired != VK_NULL_HANDLE)
        {
            ::vkDestroySemaphore(device_handle, frame.image_acquired, nullptr);
            frame.image_acquired = VK_NULL_HANDLE;
        }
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

// Makes the frame's acquire semaphore again: the acquire signalled it, but the submit that was to consume it
// failed, and the next acquire needs a semaphore that is not signalled.
auto reset_acquire_semaphore(VulkanFrame &frame) -> void
{
    if (frame.image_acquired != VK_NULL_HANDLE)
    {
        ::vkDestroySemaphore(device_handle, frame.image_acquired, nullptr);
        frame.image_acquired = VK_NULL_HANDLE;
    }

    const VkSemaphoreCreateInfo binary_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (::vkCreateSemaphore(device_handle, &binary_info, nullptr, &frame.image_acquired) != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "The frame's acquire semaphore could not be made again.");
        frame.image_acquired = VK_NULL_HANDLE;
    }
}

// The samplers the shaders use: the D3D12 static samplers, with the same filtering and the same clamping.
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
    return true;
}

auto shutdown() -> void
{
    flush();

    for (u32 i{0}; i < surfaces.capacity(); ++i)
    {
        if (surfaces.contains(i))
        {
            surfaces.remove(i);
        }
    }

    // The content: the meshes and the textures that were not removed are released (the device goes with the
    // backend).
    content::shutdown();

    // The heap: the slots that were freed are given back (the device is idle), and its set and its pool go with
    // the deferred release, before the device does.
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        srv_heap_instance.process_deferred_free(i);
    }
    srv_heap_instance.release();

    // The cached root signatures (the set-0 layouts and the pipeline layouts) go with the deferred release.
    vkx::release_root_signatures();

    // The resources that were waiting to be destroyed: the GPU is idle now.
    release_deferred_releases();

    upload::shutdown();
    shaders::shutdown();
    destroy_static_samplers();
    destroy_frames();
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

// Renders one surface: the wait, the submission and the present are its own.
auto render_surface(const SurfaceId id, const FrameInfo) -> void
{
    if (!surfaces.contains(id))
    {
        return;
    }
    VulkanSurface &surface{surfaces[id]};

    VulkanFrame &frame{frames[frame_index.load()]};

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

    if (surface.surface_lost())
    {
        // The compositor replaced the window's surface: the VkSurfaceKHR and the swapchain are made again.
        flush();
        surface.recreate_surface(surface_create_info());
        return;
    }

    // The window was resized (or the swapchain went out of date): the swapchain is recreated.
    if (surface.needs_resize(options.enable_vsync))
    {
        flush();
        surface.resize(surface_create_info());
    }

    u32 image_index{0};
    if (!surface.acquire_next_image(frame.image_acquired, image_index))
    {
        // Nothing to render to: a minimized window, or a swapchain that has to be recreated.
        return;
    }

    VK_CALL(::vkResetCommandPool(device_handle, frame.pool, 0));

    VkCommandBufferBeginInfo begin_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!VK_CALL(::vkBeginCommandBuffer(frame.buffer, &begin_info)))
    {
        log::error(log::Category::vulkan, "The frame's command buffer could not be started.");
        return;
    }

    // The image: undefined → color attachment. The old contents are dropped: the clear writes every pixel.
    VkImageMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = surface.image(image_index);
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    ::vkCmdPipelineBarrier(
        frame.buffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);

    // The clear: a color that changes every frame, so a frame that never reaches the screen is visible.
    const f32 pulse{static_cast<f32>(frame_counter % 60) / 60.f};
    const f32 red{0.2f + 0.8f * pulse};
    const f32 green{0.2f + 0.8f * (1.f - pulse)};
    const f32 blue{0.5f};

    VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = surface.image_view(image_index);
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{red, green, blue, 1.f}};

    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea.extent = {.width = surface.width(), .height = surface.height()};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;

    ::vkCmdBeginRendering(frame.buffer, &rendering);
    ::vkCmdEndRendering(frame.buffer);

    // The image: color attachment → present.
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    ::vkCmdPipelineBarrier(
        frame.buffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);

    if (!VK_CALL(::vkEndCommandBuffer(frame.buffer)))
    {
        log::error(log::Category::vulkan, "The frame's command buffer could not be finished.");
        return;
    }

    // The submit waits for the acquired image and signals the frame's timeline semaphore and the present semaphore of
    // the image.
    ++frame.fence_value;
    const VkPipelineStageFlags wait_stage{VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    VkSemaphore signal_semaphores[]{frame.timeline, surface.present_semaphore(image_index)};
    const u64 signal_values[]{frame.fence_value, 0};

    VkTimelineSemaphoreSubmitInfo timeline_info{.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    timeline_info.signalSemaphoreValueCount = static_cast<u32>(std::size(signal_values));
    timeline_info.pSignalSemaphoreValues = signal_values;

    VkSubmitInfo submit_info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit_info.pNext = &timeline_info;
    submit_info.waitSemaphoreCount = 1;
    submit_info.pWaitSemaphores = &frame.image_acquired;
    submit_info.pWaitDstStageMask = &wait_stage;
    submit_info.signalSemaphoreCount = static_cast<u32>(std::size(signal_semaphores));
    submit_info.pSignalSemaphores = signal_semaphores;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &frame.buffer;

    const VkResult submit_result{submit_to_graphics_queue(submit_info)};
    if (submit_result != VK_SUCCESS)
    {
        // The frame's semaphores were not signalled: the present would wait for them forever, and the next use of
        // this frame slot would wait for a timeline value that never comes. The frame is dropped, and the semaphores
        // that were not consumed are made again: the image's present semaphore (the submit that was to signal it
        // failed) and the frame's acquire semaphore (the acquire signalled it, the submit never consumed it).
        log::error(log::Category::vulkan, "vkQueueSubmit failed with {}.", vk_result_name(submit_result));
        --frame.fence_value;
        surface.reset_present_semaphore(image_index);
        reset_acquire_semaphore(frame);
        return;
    }

    VkPresentInfoKHR present_info{.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    const VkSwapchainKHR swapchain{surface.swapchain()};
    const VkSemaphore present_semaphore{surface.present_semaphore(image_index)};
    present_info.waitSemaphoreCount = 1;
    present_info.pWaitSemaphores = &present_semaphore;
    present_info.swapchainCount = 1;
    present_info.pSwapchains = &swapchain;
    present_info.pImageIndices = &image_index;
    surface.present_result(::vkQueuePresentKHR(queue, &present_info));

    ++frame_counter;
    // One atomic step: a load and a store would lose an advance if two frames were recorded at once.
    frame_index.store((frame_index.fetch_add(1) + 1) % frame_buffer_count);
}

} // namespace

auto render_frame(const std::span<const SurfaceFrame> surface_frames) -> void
{
    // shortcut: the surfaces are rendered one after another, so the frame has a wait, a submission and a present per
    // surface; the frame's one wait, one submission and one present come with the Vulkan gpass.
    for (const SurfaceFrame &frame : surface_frames)
    {
        render_surface(frame.surface.get_id(), frame.info);
    }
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
    if (::vkSetDebugUtilsObjectNameEXT == nullptr || device_handle == VK_NULL_HANDLE)
    {
        return;
    }
    VkDebugUtilsObjectNameInfoEXT info{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = type;
    info.objectHandle = object;
    info.pObjectName = name.c_str();
    ::vkSetDebugUtilsObjectNameEXT(device_handle, &info);
}

}
