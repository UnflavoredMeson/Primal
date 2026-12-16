// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanCore.h"

#include "Graphics/Vulkan/VulkanMemoryAllocator.h"
#include "Utilities/FreeList.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

namespace primal::graphics::vulkan::core
{
namespace
{

constexpr const char *validation_layer_name{"VK_LAYER_KHRONOS_validation"};

// The instance, the device and the queue.
VkInstance instance{VK_NULL_HANDLE};
VkPhysicalDevice physical_device{VK_NULL_HANDLE};
VkDevice device{VK_NULL_HANDLE};
VkQueue queue{VK_NULL_HANDLE};
u32 queue_family{0};

// The debug messenger and the validation counters. The counters are atomic: the layer calls the callback from
// whichever thread made the Vulkan call.
VkDebugUtilsMessengerEXT messenger{VK_NULL_HANDLE};
std::atomic<u32> validation_error_count{0};
std::atomic<u32> validation_warning_count{0};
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
u32 frame_index{0};
u64 frame_counter{0};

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
        ++validation_error_count;
        log::error(log::Category::vulkan, "Validation: {}", message);
    }
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
    {
        ++validation_warning_count;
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

// The features the engine needs. The 1.2 and 1.3 features are in their own structs, chained into the features. The
// float16 feature lives in the 1.2 struct: the separate one may not be in the chain next to it.
struct DeviceFeatures
{
    VkPhysicalDeviceVulkan13Features vulkan13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features vulkan12{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = &vulkan13};
    VkPhysicalDeviceFeatures2 features{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &vulkan12};
};

auto is_device_suitable(const VkPhysicalDevice candidate) -> bool
{
    VkPhysicalDeviceProperties properties{};
    ::vkGetPhysicalDeviceProperties(candidate, &properties);
    if (properties.apiVersion < minimum_api_version)
    {
        log::debug(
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
        log::debug(log::Category::vulkan, "{}: no swapchain support.", properties.deviceName);
        return false;
    }

    DeviceFeatures supported{};
    ::vkGetPhysicalDeviceFeatures2(candidate, &supported.features);
    if (supported.features.features.shaderInt16 != VK_TRUE || supported.vulkan12.shaderFloat16 != VK_TRUE ||
        supported.vulkan12.timelineSemaphore != VK_TRUE || supported.vulkan13.dynamicRendering != VK_TRUE ||
        supported.vulkan13.synchronization2 != VK_TRUE)
    {
        log::debug(log::Category::vulkan, "{}: missing a feature the engine needs.", properties.deviceName);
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
            physical_device = candidate;
        }
    }
    if (physical_device == VK_NULL_HANDLE)
    {
        log::error(log::Category::vulkan, "No Vulkan device supports what the engine needs.");
        return false;
    }

    queue_family = find_graphics_queue_family(physical_device);
    if (queue_family == u32_invalid_id)
    {
        log::error(log::Category::vulkan, "The Vulkan device has no graphics and compute queue family.");
        return false;
    }

    VkPhysicalDeviceProperties properties{};
    ::vkGetPhysicalDeviceProperties(physical_device, &properties);
    log::info(log::Category::vulkan, "Vulkan device: {}", properties.deviceName);

    // The extensions the later issues need. They are reported when they are missing, not required yet.
    u32 extension_count{0};
    ::vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &extension_count, nullptr);
    utl::vector<VkExtensionProperties> extensions(extension_count);
    if (extension_count)
    {
        ::vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &extension_count, extensions.data());
    }

    utl::vector<const char *> device_extensions;
    device_extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    for (const char *const name :
         {VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME, VK_EXT_MUTABLE_DESCRIPTOR_TYPE_EXTENSION_NAME})
    {
        if (has_extension(extensions, name))
        {
            device_extensions.push_back(name);
        }
        else
        {
            log::warning(log::Category::vulkan, "The Vulkan device has no {} support.", name);
        }
    }

    DeviceFeatures enabled{};
    enabled.features.features.shaderInt16 = VK_TRUE;
    enabled.vulkan12.shaderFloat16 = VK_TRUE;
    enabled.vulkan12.timelineSemaphore = VK_TRUE;
    enabled.vulkan13.dynamicRendering = VK_TRUE;
    enabled.vulkan13.synchronization2 = VK_TRUE;

    const f32 priority{1.f};
    VkDeviceQueueCreateInfo queue_info{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex = queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;

    VkDeviceCreateInfo device_info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.pNext = &enabled.features;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    device_info.enabledExtensionCount = static_cast<u32>(device_extensions.size());
    device_info.ppEnabledExtensionNames = device_extensions.data();

    if (::vkCreateDevice(physical_device, &device_info, nullptr, &device) != VK_SUCCESS)
    {
        log::error(log::Category::vulkan, "vkCreateDevice failed.");
        device = VK_NULL_HANDLE;
        return false;
    }

    if (!loader::load_device_functions(device))
    {
        return false;
    }
    loader::load_optional_device_functions(device);

    // The swapchain functions come with the VK_KHR_swapchain extension, which the device must have.
    if (::vkCreateSwapchainKHR == nullptr || ::vkDestroySwapchainKHR == nullptr ||
        ::vkGetSwapchainImagesKHR == nullptr || ::vkAcquireNextImageKHR == nullptr || ::vkQueuePresentKHR == nullptr)
    {
        log::error(log::Category::vulkan, "The Vulkan device has no swapchain functions.");
        return false;
    }

    ::vkGetDeviceQueue(device, queue_family, 0, &queue);
    return true;
}

auto create_frames() -> bool
{
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        VulkanFrame &frame{frames[i]};

        VkCommandPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool_info.queueFamilyIndex = queue_family;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        if (::vkCreateCommandPool(device, &pool_info, nullptr, &frame.pool) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkCreateCommandPool failed.");
            return false;
        }

        VkCommandBufferAllocateInfo buffer_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        buffer_info.commandPool = frame.pool;
        buffer_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        buffer_info.commandBufferCount = 1;
        if (::vkAllocateCommandBuffers(device, &buffer_info, &frame.buffer) != VK_SUCCESS)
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
        if (::vkCreateSemaphore(device, &semaphore_info, nullptr, &frame.timeline) != VK_SUCCESS)
        {
            log::error(log::Category::vulkan, "vkCreateSemaphore failed.");
            return false;
        }

        const VkSemaphoreCreateInfo binary_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        if (::vkCreateSemaphore(device, &binary_info, nullptr, &frame.image_acquired) != VK_SUCCESS)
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
            ::vkDestroySemaphore(device, frame.image_acquired, nullptr);
            frame.image_acquired = VK_NULL_HANDLE;
        }
        if (frame.timeline != VK_NULL_HANDLE)
        {
            ::vkDestroySemaphore(device, frame.timeline, nullptr);
            frame.timeline = VK_NULL_HANDLE;
        }
        if (frame.pool != VK_NULL_HANDLE)
        {
            ::vkDestroyCommandPool(device, frame.pool, nullptr);
            frame.pool = VK_NULL_HANDLE;
        }
        frame.buffer = VK_NULL_HANDLE;
        frame.fence_value = 0;
    }
    frame_index = 0;
}

// Waits for the GPU to be done with everything.
auto flush() -> void
{
    if (device != VK_NULL_HANDLE)
    {
        ::vkDeviceWaitIdle(device);
    }
}

auto surface_create_info() -> SurfaceCreateInfo
{
    return SurfaceCreateInfo{
        .instance = instance,
        .physical_device = physical_device,
        .device = device,
        .queue_family = queue_family,
        .vsync = options.enable_vsync,
    };
}

}

auto initialize() -> bool
{
    validation_error_count = 0;
    validation_warning_count = 0;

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
    if (!memory::create_allocator(instance, physical_device, device))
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

    destroy_frames();
    memory::destroy_allocator();

    if (messenger != VK_NULL_HANDLE)
    {
        ::vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
        messenger = VK_NULL_HANDLE;
    }
    if (device != VK_NULL_HANDLE)
    {
        ::vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
    }
    if (instance != VK_NULL_HANDLE)
    {
        ::vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
    physical_device = VK_NULL_HANDLE;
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

auto render_surface(const SurfaceId id, const FrameInfo) -> void
{
    if (!surfaces.contains(id))
    {
        return;
    }
    VulkanSurface &surface{surfaces[id]};

    VulkanFrame &frame{frames[frame_index]};

    // Wait for the GPU to be done with this frame's resources: they are used by the frame that is three frames old.
    if (frame.fence_value > 0)
    {
        VkSemaphoreWaitInfo wait_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
        wait_info.semaphoreCount = 1;
        wait_info.pSemaphores = &frame.timeline;
        wait_info.pValues = &frame.fence_value;
        VK_CALL(::vkWaitSemaphores(device, &wait_info, UINT64_MAX));
    }

    // The window was resized (or the swapchain went out of date): the swapchain is recreated.
    if (surface.needs_resize(options.enable_vsync))
    {
        flush();
        surface.resize(surface_create_info());
    }

    if (surface.surface_lost())
    {
        // The compositor replaced the window's surface: the VkSurfaceKHR and the swapchain are made again.
        flush();
        surface.recreate_surface(surface_create_info());
        return;
    }

    u32 image_index{0};
    if (!surface.acquire_next_image(frame.image_acquired, image_index))
    {
        // Nothing to render to: a minimized window, or a swapchain that has to be recreated.
        return;
    }

    VK_CALL(::vkResetCommandPool(device, frame.pool, 0));

    VkCommandBufferBeginInfo begin_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CALL(::vkBeginCommandBuffer(frame.buffer, &begin_info));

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

    VK_CALL(::vkEndCommandBuffer(frame.buffer));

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

    const VkResult submit_result{::vkQueueSubmit(queue, 1, &submit_info, VK_NULL_HANDLE)};
    if (submit_result != VK_SUCCESS)
    {
        // The frame's semaphores were not signalled: the present would wait for them forever, and the next use of
        // this frame slot would wait for a timeline value that never comes. The frame is dropped.
        log::error(log::Category::vulkan, "vkQueueSubmit failed with {}.", vk_result_name(submit_result));
        --frame.fence_value;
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
    frame_index = (frame_index + 1) % frame_buffer_count;
}

auto validation_stats() -> ValidationStats
{
    return ValidationStats{
        .is_enabled = validation_enabled,
        .error_count = validation_error_count.load(),
        .warning_count = validation_warning_count.load(),
    };
}

}
