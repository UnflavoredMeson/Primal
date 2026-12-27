// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanCompute.h"

#include "Common/PlatformDetection.h"
#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "Graphics/Renderer.h"
#include "Graphics/Vulkan/VulkanLoader.h"
#include "Platform/Platform.h"
#include "ToolsCommon.h"

#include <DirectXTex.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>
import primal.shader_pack;

namespace primal::tools::gpu
{
namespace
{

namespace loader = primal::graphics::vulkan::loader;

constexpr u32 group_size{16};
constexpr VkFormat output_format{VK_FORMAT_R32G32B32A32_SFLOAT};
constexpr std::array<std::string_view, std::to_underlying(Shader::count)> shader_names{
    "EquirectangularToCubeMapCS",
    "PrefilterDiffuseEnvMapCS",
    "PrefilterSpecularEnvMapCS",
    "ComputeBrdfIntegrationLutCS"};
constexpr u32 env_map_binding{0};
constexpr u32 output_binding{1};
constexpr u32 sampler_binding{2};
constexpr u32 cube_map_binding{3};
static_assert(sizeof(Constants) == 16);

std::mutex context_mutex;
std::atomic<u32> validation_messages{};

struct Context
{
    VkInstance instance{VK_NULL_HANDLE};
    VkDebugUtilsMessengerEXT messenger{VK_NULL_HANDLE};
    VkPhysicalDevice physical_device{VK_NULL_HANDLE};
    VkDevice device{VK_NULL_HANDLE};
    VkQueue queue{VK_NULL_HANDLE};
    VkCommandPool command_pool{VK_NULL_HANDLE};
    VkDescriptorSetLayout descriptor_layout{VK_NULL_HANDLE};
    VkPipelineLayout pipeline_layout{VK_NULL_HANDLE};
    VkSampler sampler{VK_NULL_HANDLE};
    std::array<VkPipeline, std::to_underlying(Shader::count)> pipelines{};
    VkPhysicalDeviceMemoryProperties memory_properties{};
    VkFormat input_format{VK_FORMAT_UNDEFINED};
    u32 max_image_size{};
    u32 max_array_layers{};
    std::array<u32, 3> max_workgroup_count{};
};

std::optional<Context> context;
bool creation_failed{};
GpuError creation_error{GpuError::no_device};

[[nodiscard]] auto succeeded(const VkResult result, const char *const operation) -> bool
{
    if (result == VK_SUCCESS)
    {
        return true;
    }
    log::error(log::Category::vulkan, "{} failed with VkResult {}", operation, std::to_underlying(result));
    return false;
}

auto validation_callback(
    const VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT *const data,
    void *) -> VkBool32
{
    if ((severity &
         (VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)) != 0)
    {
        validation_messages.fetch_add(1, std::memory_order_relaxed);
        log::warning(
            log::Category::vulkan,
            "{}",
            data != nullptr && data->pMessage != nullptr ? data->pMessage : "Validation message");
    }
    return VK_FALSE;
}

[[nodiscard]] auto validation_wanted() -> bool
{
#if defined(_DEBUG)
    constexpr const char *name{"PRIMAL_VULKAN_VALIDATION"};
#if PRIMAL_PLATFORM_WINDOWS
    char *value{nullptr};
    size_t size{};
    if (_dupenv_s(&value, &size, name) != 0 || value == nullptr)
    {
        return true;
    }
    const bool wanted{std::string_view{value} != "0"};
    std::free(value);
    return wanted;
#else
    const char *const value{std::getenv(name)};
    return value == nullptr || std::string_view{value} != "0";
#endif
#else
    return false;
#endif
}

[[nodiscard]] auto has_instance_layer(const std::string_view name) -> bool
{
    u32 count{};
    if (!succeeded(::vkEnumerateInstanceLayerProperties(&count, nullptr), "vkEnumerateInstanceLayerProperties"))
    {
        return false;
    }
    std::vector<VkLayerProperties> layers(count);
    if (count != 0 &&
        !succeeded(::vkEnumerateInstanceLayerProperties(&count, layers.data()), "vkEnumerateInstanceLayerProperties"))
    {
        return false;
    }
    return std::ranges::any_of(layers, [name](const VkLayerProperties &layer) { return name == layer.layerName; });
}

[[nodiscard]] auto has_instance_extension(const std::string_view name) -> bool
{
    u32 count{};
    if (!succeeded(
            ::vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr),
            "vkEnumerateInstanceExtensionProperties"))
    {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (count != 0 && !succeeded(
                          ::vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()),
                          "vkEnumerateInstanceExtensionProperties"))
    {
        return false;
    }
    return std::ranges::any_of(
        extensions, [name](const VkExtensionProperties &extension) { return name == extension.extensionName; });
}

[[nodiscard]] auto has_device_extension(const VkPhysicalDevice device, const std::string_view name) -> bool
{
    u32 count{};
    if (!succeeded(
            ::vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr),
            "vkEnumerateDeviceExtensionProperties"))
    {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (count != 0 && !succeeded(
                          ::vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()),
                          "vkEnumerateDeviceExtensionProperties"))
    {
        return false;
    }
    return std::ranges::any_of(
        extensions, [name](const VkExtensionProperties &extension) { return name == extension.extensionName; });
}

[[nodiscard]] auto compute_queue_family(const VkPhysicalDevice device) -> std::optional<u32>
{
    u32 count{};
    ::vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    if (count != 0)
    {
        ::vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
    }
    for (u32 index{}; index < count; ++index)
    {
        if ((families[index].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0 && families[index].queueCount != 0)
        {
            return index;
        }
    }
    return std::nullopt;
}

[[nodiscard]] constexpr auto device_rank(const VkPhysicalDeviceType type) -> u32
{
    switch (type)
    {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 4;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
        case VK_PHYSICAL_DEVICE_TYPE_CPU: return 1;
        default: return 0;
    }
}

auto destroy_context(Context &current) -> void
{
    if (current.device != VK_NULL_HANDLE)
    {
        if (::vkDeviceWaitIdle != nullptr)
        {
            (void)::vkDeviceWaitIdle(current.device);
        }
        for (const VkPipeline pipeline : current.pipelines)
        {
            if (pipeline != VK_NULL_HANDLE && ::vkDestroyPipeline != nullptr)
            {
                ::vkDestroyPipeline(current.device, pipeline, nullptr);
            }
        }
        if (current.sampler != VK_NULL_HANDLE && ::vkDestroySampler != nullptr)
        {
            ::vkDestroySampler(current.device, current.sampler, nullptr);
        }
        if (current.pipeline_layout != VK_NULL_HANDLE && ::vkDestroyPipelineLayout != nullptr)
        {
            ::vkDestroyPipelineLayout(current.device, current.pipeline_layout, nullptr);
        }
        if (current.descriptor_layout != VK_NULL_HANDLE && ::vkDestroyDescriptorSetLayout != nullptr)
        {
            ::vkDestroyDescriptorSetLayout(current.device, current.descriptor_layout, nullptr);
        }
        if (current.command_pool != VK_NULL_HANDLE && ::vkDestroyCommandPool != nullptr)
        {
            ::vkDestroyCommandPool(current.device, current.command_pool, nullptr);
        }
        if (::vkDestroyDevice != nullptr)
        {
            ::vkDestroyDevice(current.device, nullptr);
        }
        current.device = VK_NULL_HANDLE;
    }
    if (current.messenger != VK_NULL_HANDLE && ::vkDestroyDebugUtilsMessengerEXT != nullptr)
    {
        ::vkDestroyDebugUtilsMessengerEXT(current.instance, current.messenger, nullptr);
    }
    if (current.instance != VK_NULL_HANDLE && ::vkDestroyInstance != nullptr)
    {
        ::vkDestroyInstance(current.instance, nullptr);
    }
    current.instance = VK_NULL_HANDLE;
}

[[nodiscard]] auto read_shader_pack(std::vector<u8> &bytes) -> std::expected<void, GpuError>
{
    const std::filesystem::path executable_directory{platform::executable_directory()};
    if (executable_directory.empty())
    {
        log::error(log::Category::tools, "Unable to resolve the ContentTools executable directory for its shader pack");
        return std::unexpected{GpuError::no_shaders};
    }
    const std::filesystem::path path{executable_directory / "shaders" / "ContentTools.shaderpack"};
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file)
    {
        log::error(log::Category::tools, "IBL Vulkan shader pack does not exist: {}", path_utf8(path));
        return std::unexpected{GpuError::no_shaders};
    }
    const std::streampos end{file.tellg()};
    if (end <= 0 || static_cast<u64>(end) > std::numeric_limits<size_t>::max() ||
        static_cast<u64>(end) > static_cast<u64>(std::numeric_limits<std::streamsize>::max()))
    {
        log::error(log::Category::tools, "IBL Vulkan shader pack is empty or too large: {}", path_utf8(path));
        return std::unexpected{GpuError::no_shaders};
    }
    bytes.resize(static_cast<size_t>(end));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
    {
        log::error(log::Category::tools, "Failed to read IBL Vulkan shader pack: {}", path_utf8(path));
        return std::unexpected{GpuError::no_shaders};
    }
    return {};
}

[[nodiscard]] auto create_pipelines(Context &current) -> std::expected<void, GpuError>
{
    constexpr std::array<VkDescriptorSetLayoutBinding, 4> bindings{
        {{.binding = env_map_binding,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
          .pImmutableSamplers = nullptr},
         {.binding = output_binding,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
          .pImmutableSamplers = nullptr},
         {.binding = sampler_binding,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
          .pImmutableSamplers = nullptr},
         {.binding = cube_map_binding,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
          .pImmutableSamplers = nullptr}}};
    const VkDescriptorSetLayoutCreateInfo descriptor_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
        .bindingCount = static_cast<u32>(bindings.size()),
        .pBindings = bindings.data(),
    };
    if (!succeeded(
            ::vkCreateDescriptorSetLayout(current.device, &descriptor_info, nullptr, &current.descriptor_layout),
            "vkCreateDescriptorSetLayout"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    constexpr VkPushConstantRange constants{
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(Constants),
    };
    const VkPipelineLayoutCreateInfo layout_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &current.descriptor_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &constants,
    };
    if (!succeeded(
            ::vkCreatePipelineLayout(current.device, &layout_info, nullptr, &current.pipeline_layout),
            "vkCreatePipelineLayout"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }

    const VkSamplerCreateInfo sampler_info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .maxLod = VK_LOD_CLAMP_NONE,
    };
    if (!succeeded(::vkCreateSampler(current.device, &sampler_info, nullptr, &current.sampler), "vkCreateSampler"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }

    std::vector<u8> pack;
    const auto pack_read{read_shader_pack(pack)};
    if (!pack_read)
    {
        return std::unexpected{pack_read.error()};
    }
    std::vector<content::shader_pack::Group> groups;
    if (!content::shader_pack::read(pack, graphics::GraphicsPlatform::vulkan, groups))
    {
        log::error(log::Category::tools, "ContentTools shader pack does not contain Vulkan SPIR-V shaders");
        return std::unexpected{GpuError::no_shaders};
    }

    for (size_t index{}; index < shader_names.size(); ++index)
    {
        const auto group{std::ranges::find(groups, shader_names[index], &content::shader_pack::Group::name)};
        if (group == groups.end() || group->shaders.empty() || group->shaders.front() == nullptr)
        {
            log::error(
                log::Category::tools, "IBL shader {} is missing from ContentTools.shaderpack", shader_names[index]);
            return std::unexpected{GpuError::no_shaders};
        }
        const auto *const shader{reinterpret_cast<const content::CompiledShader *>(group->shaders.front())};
        const u64 code_size{shader->byte_code_size()};
        if (shader->byte_code() == nullptr || code_size == 0 || code_size % sizeof(u32) != 0 ||
            code_size > std::numeric_limits<size_t>::max())
        {
            log::error(log::Category::tools, "IBL shader {} has invalid SPIR-V bytecode", shader_names[index]);
            return std::unexpected{GpuError::no_shaders};
        }
        std::vector<u32> code(static_cast<size_t>(code_size / sizeof(u32)));
        std::memcpy(code.data(), shader->byte_code(), static_cast<size_t>(code_size));
        const VkShaderModuleCreateInfo module_info{
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = static_cast<size_t>(code_size),
            .pCode = code.data(),
        };
        VkShaderModule module{VK_NULL_HANDLE};
        if (!succeeded(::vkCreateShaderModule(current.device, &module_info, nullptr, &module), "vkCreateShaderModule"))
        {
            return std::unexpected{GpuError::gpu_failure};
        }
        const VkComputePipelineCreateInfo pipeline_info{
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .stage =
                {
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                    .module = module,
                    .pName = "main",
                },
            .layout = current.pipeline_layout,
        };
        const VkResult pipeline_result{::vkCreateComputePipelines(
            current.device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &current.pipelines[index])};
        ::vkDestroyShaderModule(current.device, module, nullptr);
        if (!succeeded(pipeline_result, "vkCreateComputePipelines"))
        {
            return std::unexpected{GpuError::gpu_failure};
        }
    }
    return {};
}

[[nodiscard]] auto create_context() -> std::expected<Context, GpuError>
{
    Context current{};
    const auto fail{
        [&current](const GpuError error) -> std::expected<Context, GpuError>
        {
            destroy_context(current);
            return std::unexpected{error};
        }};

    if (!loader::load_library() || !loader::load_global_functions())
    {
        return fail(GpuError::no_device);
    }
    u32 instance_version{VK_API_VERSION_1_0};
    if (!succeeded(::vkEnumerateInstanceVersion(&instance_version), "vkEnumerateInstanceVersion") ||
        instance_version < VK_API_VERSION_1_3)
    {
        log::error(log::Category::tools, "IBL Vulkan requires Vulkan 1.3");
        return fail(GpuError::no_device);
    }

    constexpr char validation_layer[]{"VK_LAYER_KHRONOS_validation"};
    const bool validation_requested{validation_wanted()};
    const bool validation_layer_available{validation_requested && has_instance_layer(validation_layer)};
    if (validation_requested && !validation_layer_available)
    {
        log::warning(log::Category::tools, "VK_LAYER_KHRONOS_validation is unavailable; Vulkan validation is disabled");
    }
    const bool enable_validation{validation_requested && validation_layer_available};
    const bool enable_debug_utils{enable_validation && has_instance_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)};
    const char *const enabled_layers[]{validation_layer};
    const char *const enabled_extensions[]{VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
    const VkApplicationInfo application_info{
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "Primal ContentTools",
        .applicationVersion = 1,
        .pEngineName = "Primal",
        .engineVersion = 1,
        .apiVersion = VK_API_VERSION_1_3,
    };
    const VkInstanceCreateInfo instance_info{
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &application_info,
        .enabledLayerCount = enable_validation ? 1u : 0u,
        .ppEnabledLayerNames = enable_validation ? enabled_layers : nullptr,
        .enabledExtensionCount = enable_debug_utils ? 1u : 0u,
        .ppEnabledExtensionNames = enable_debug_utils ? enabled_extensions : nullptr,
    };
    if (!succeeded(::vkCreateInstance(&instance_info, nullptr, &current.instance), "vkCreateInstance"))
    {
        return fail(GpuError::no_device);
    }
    if (!loader::load_instance_functions(current.instance))
    {
        return fail(GpuError::no_device);
    }
    if (enable_debug_utils)
    {
        loader::load_debug_utils_functions(current.instance);
        if (::vkCreateDebugUtilsMessengerEXT == nullptr || ::vkDestroyDebugUtilsMessengerEXT == nullptr)
        {
            log::warning(log::Category::tools, "Vulkan debug utils functions are unavailable");
        }
        else
        {
            const VkDebugUtilsMessengerCreateInfoEXT messenger_info{
                .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
                .messageSeverity =
                    VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
                .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
                .pfnUserCallback = validation_callback,
            };
            if (!succeeded(
                    ::vkCreateDebugUtilsMessengerEXT(current.instance, &messenger_info, nullptr, &current.messenger),
                    "vkCreateDebugUtilsMessengerEXT"))
            {
                return fail(GpuError::gpu_failure);
            }
        }
    }

    u32 physical_device_count{};
    if (!succeeded(
            ::vkEnumeratePhysicalDevices(current.instance, &physical_device_count, nullptr),
            "vkEnumeratePhysicalDevices") ||
        physical_device_count == 0)
    {
        log::error(log::Category::tools, "No Vulkan physical devices are available for IBL compute");
        return fail(GpuError::no_device);
    }
    std::vector<VkPhysicalDevice> devices(physical_device_count);
    if (!succeeded(
            ::vkEnumeratePhysicalDevices(current.instance, &physical_device_count, devices.data()),
            "vkEnumeratePhysicalDevices"))
    {
        return fail(GpuError::no_device);
    }

    std::optional<u32> queue_family{};
    u32 best_rank{};
    VkPhysicalDeviceProperties chosen_properties{};
    for (const VkPhysicalDevice device : devices)
    {
        VkPhysicalDeviceProperties properties{};
        ::vkGetPhysicalDeviceProperties(device, &properties);
        const auto family{compute_queue_family(device)};
        const u32 rank{device_rank(properties.deviceType)};
        if (family && properties.apiVersion >= VK_API_VERSION_1_3 && rank > best_rank &&
            has_device_extension(device, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME))
        {
            best_rank = rank;
            queue_family = family;
            current.physical_device = device;
            chosen_properties = properties;
        }
    }
    if (current.physical_device == VK_NULL_HANDLE || !queue_family)
    {
        log::error(
            log::Category::tools, "No Vulkan 1.3 device with a compute queue and VK_KHR_push_descriptor is available");
        return fail(GpuError::no_device);
    }

    VkFormatProperties format_properties{};
    ::vkGetPhysicalDeviceFormatProperties(current.physical_device, output_format, &format_properties);
    constexpr VkFormatFeatureFlags output_features{
        VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT};
    if ((format_properties.optimalTilingFeatures & output_features) != output_features)
    {
        log::error(log::Category::tools, "Vulkan device does not support R32G32B32A32_SFLOAT storage output");
        return fail(GpuError::no_device);
    }
    ::vkGetPhysicalDeviceFormatProperties(current.physical_device, VK_FORMAT_R32G32B32A32_SFLOAT, &format_properties);
    constexpr VkFormatFeatureFlags sampled_linear{
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT};
    if ((format_properties.optimalTilingFeatures & sampled_linear) == sampled_linear)
    {
        current.input_format = VK_FORMAT_R32G32B32A32_SFLOAT;
    }
    else
    {
        ::vkGetPhysicalDeviceFormatProperties(
            current.physical_device, VK_FORMAT_R16G16B16A16_SFLOAT, &format_properties);
        if ((format_properties.optimalTilingFeatures & sampled_linear) != sampled_linear)
        {
            log::error(
                log::Category::tools, "Vulkan device supports no linearly-filterable floating-point IBL input format");
            return fail(GpuError::no_device);
        }
        current.input_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    }
    current.max_image_size = chosen_properties.limits.maxImageDimension2D;
    current.max_array_layers = chosen_properties.limits.maxImageArrayLayers;
    std::copy_n(
        chosen_properties.limits.maxComputeWorkGroupCount,
        current.max_workgroup_count.size(),
        current.max_workgroup_count.begin());
    ::vkGetPhysicalDeviceMemoryProperties(current.physical_device, &current.memory_properties);
    log::info(log::Category::tools, "IBL Vulkan compute device: {}", chosen_properties.deviceName);

    constexpr f32 queue_priority{1.0f};
    const VkDeviceQueueCreateInfo queue_info{
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = *queue_family,
        .queueCount = 1,
        .pQueuePriorities = &queue_priority,
    };
    const char *const push_descriptor_extension{VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
    const VkDeviceCreateInfo device_info{
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queue_info,
        .enabledExtensionCount = 1,
        .ppEnabledExtensionNames = &push_descriptor_extension,
    };
    if (!succeeded(::vkCreateDevice(current.physical_device, &device_info, nullptr, &current.device), "vkCreateDevice"))
    {
        return fail(GpuError::no_device);
    }
    if (!loader::load_device_functions(current.device))
    {
        return fail(GpuError::gpu_failure);
    }
    loader::load_optional_device_functions(current.device);
    if (::vkCmdPushDescriptorSetKHR == nullptr)
    {
        // The device was chosen for its VK_KHR_push_descriptor support, so the function must be there.
        return fail(GpuError::no_device);
    }
    ::vkGetDeviceQueue(current.device, *queue_family, 0, &current.queue);
    const VkCommandPoolCreateInfo pool_info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = *queue_family,
    };
    if (!succeeded(
            ::vkCreateCommandPool(current.device, &pool_info, nullptr, &current.command_pool), "vkCreateCommandPool"))
    {
        return fail(GpuError::gpu_failure);
    }
    const auto pipelines{create_pipelines(current)};
    if (!pipelines)
    {
        return fail(pipelines.error());
    }
    return current;
}

[[nodiscard]] auto get_context() -> std::expected<Context *, GpuError>
{
    if (context)
    {
        return &*context;
    }
    if (creation_failed)
    {
        return std::unexpected{creation_error};
    }
    auto created{create_context()};
    if (!created)
    {
        creation_failed = true;
        creation_error = created.error();
        return std::unexpected{creation_error};
    }
    context.emplace(*created);
    return &*context;
}

class RunResources
{
  public:
    explicit RunResources(const Context &current)
        : _context{current}
    {
    }

    RunResources(const RunResources &) = delete;
    auto operator=(const RunResources &) -> RunResources & = delete;

    ~RunResources()
    {
        for (const VkImageView view : _views)
        {
            ::vkDestroyImageView(_context.device, view, nullptr);
        }
        for (const VkImage image : _images)
        {
            ::vkDestroyImage(_context.device, image, nullptr);
        }
        for (const VkBuffer buffer : _buffers)
        {
            ::vkDestroyBuffer(_context.device, buffer, nullptr);
        }
        for (const VkDeviceMemory memory : _memory)
        {
            ::vkFreeMemory(_context.device, memory, nullptr);
        }
    }

    [[nodiscard]] auto buffer(const VkDeviceSize size, const VkBufferUsageFlags usage) -> std::pair<VkBuffer, u8 *>
    {
        const VkBufferCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = size,
            .usage = usage,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        };
        VkBuffer buffer{VK_NULL_HANDLE};
        if (size == 0 || !succeeded(::vkCreateBuffer(_context.device, &info, nullptr, &buffer), "vkCreateBuffer"))
        {
            return {};
        }
        _buffers.emplace_back(buffer);
        VkMemoryRequirements requirements{};
        ::vkGetBufferMemoryRequirements(_context.device, buffer, &requirements);
        constexpr VkMemoryPropertyFlags host_memory{
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT};
        VkDeviceMemory memory{VK_NULL_HANDLE};
        if ((usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT) != 0)
        {
            memory = allocate(requirements, host_memory | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        }
        if (memory == VK_NULL_HANDLE)
        {
            memory = allocate(requirements, host_memory);
        }
        if (memory == VK_NULL_HANDLE ||
            !succeeded(::vkBindBufferMemory(_context.device, buffer, memory, 0), "vkBindBufferMemory"))
        {
            return {};
        }
        void *mapped{};
        if (!succeeded(::vkMapMemory(_context.device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory"))
        {
            return {};
        }
        return {buffer, static_cast<u8 *>(mapped)};
    }

    [[nodiscard]] auto image(const VkImageCreateInfo &info) -> VkImage
    {
        VkImage image{VK_NULL_HANDLE};
        if (!succeeded(::vkCreateImage(_context.device, &info, nullptr, &image), "vkCreateImage"))
        {
            return VK_NULL_HANDLE;
        }
        _images.emplace_back(image);
        VkMemoryRequirements requirements{};
        ::vkGetImageMemoryRequirements(_context.device, image, &requirements);
        VkDeviceMemory memory{allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        if (memory == VK_NULL_HANDLE)
        {
            memory = allocate(requirements, 0);
        }
        if (memory == VK_NULL_HANDLE ||
            !succeeded(::vkBindImageMemory(_context.device, image, memory, 0), "vkBindImageMemory"))
        {
            return VK_NULL_HANDLE;
        }
        return image;
    }

    [[nodiscard]] auto view(
        const VkImage image,
        const VkImageViewType type,
        const VkFormat format,
        const VkImageSubresourceRange &range) -> VkImageView
    {
        const VkImageViewCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = image,
            .viewType = type,
            .format = format,
            .subresourceRange = range,
        };
        VkImageView view{VK_NULL_HANDLE};
        if (!succeeded(::vkCreateImageView(_context.device, &info, nullptr, &view), "vkCreateImageView"))
        {
            return VK_NULL_HANDLE;
        }
        _views.emplace_back(view);
        return view;
    }

  private:
    [[nodiscard]] auto allocate(const VkMemoryRequirements &requirements, const VkMemoryPropertyFlags properties)
        -> VkDeviceMemory
    {
        for (u32 index{}; index < _context.memory_properties.memoryTypeCount; ++index)
        {
            if ((requirements.memoryTypeBits & (1u << index)) == 0 ||
                (_context.memory_properties.memoryTypes[index].propertyFlags & properties) != properties)
            {
                continue;
            }
            const VkMemoryAllocateInfo info{
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .allocationSize = requirements.size,
                .memoryTypeIndex = index,
            };
            VkDeviceMemory memory{VK_NULL_HANDLE};
            if (!succeeded(::vkAllocateMemory(_context.device, &info, nullptr, &memory), "vkAllocateMemory"))
            {
                return VK_NULL_HANDLE;
            }
            _memory.emplace_back(memory);
            return memory;
        }
        return VK_NULL_HANDLE;
    }

    const Context &_context;
    std::vector<VkBuffer> _buffers;
    std::vector<VkImage> _images;
    std::vector<VkImageView> _views;
    std::vector<VkDeviceMemory> _memory;
};

auto image_barrier(
    const VkCommandBuffer command_buffer,
    const VkImage image,
    const u32 mip_levels,
    const u32 layers,
    const VkImageLayout old_layout,
    const VkImageLayout new_layout,
    const VkAccessFlags source_access,
    const VkAccessFlags destination_access,
    const VkPipelineStageFlags source_stage,
    const VkPipelineStageFlags destination_stage) -> void
{
    const VkImageMemoryBarrier barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = source_access,
        .dstAccessMask = destination_access,
        .oldLayout = old_layout,
        .newLayout = new_layout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange =
            {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = mip_levels,
                .baseArrayLayer = 0,
                .layerCount = layers,
            },
    };
    ::vkCmdPipelineBarrier(command_buffer, source_stage, destination_stage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

[[nodiscard]] auto max_mip_levels(u32 width, u32 height) -> u32;

[[nodiscard]] auto valid_input(const Input &input) -> bool
{
    if (input.width == 0 || input.height == 0 || input.layers == 0 || input.mip_levels == 0 ||
        input.layers > std::numeric_limits<u32>::max() / input.mip_levels ||
        input.layers > std::numeric_limits<size_t>::max() / input.mip_levels ||
        input.mip_levels > max_mip_levels(input.width, input.height) ||
        input.images.size() != static_cast<size_t>(input.layers) * input.mip_levels)
    {
        return false;
    }
    for (u32 layer{}; layer < input.layers; ++layer)
    {
        for (u32 mip{}; mip < input.mip_levels; ++mip)
        {
            const DirectX::Image &image{input.images[size_t{layer} * input.mip_levels + mip]};
            const u32 width{std::max(input.width >> mip, 1u)};
            const u32 height{std::max(input.height >> mip, 1u)};
            if (image.pixels == nullptr || image.width != width || image.height != height ||
                image.format != DXGI_FORMAT_R32G32B32A32_FLOAT || image.rowPitch < size_t{width} * sizeof(f32) * 4)
            {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] auto max_mip_levels(const u32 width, const u32 height) -> u32
{
    u32 count{1};
    for (u32 dimension{std::max(width, height)}; dimension > 1; dimension >>= 1)
    {
        ++count;
    }
    return count;
}

[[nodiscard]] auto upload_input(
    const Context &current,
    RunResources &resources,
    const VkCommandBuffer command_buffer,
    const Input &input) -> std::expected<VkImage, GpuError>
{
    const u32 texel_size{current.input_format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8u : 16u};
    const DXGI_FORMAT staging_format{
        current.input_format == VK_FORMAT_R16G16B16A16_SFLOAT ? DXGI_FORMAT_R16G16B16A16_FLOAT
                                                              : DXGI_FORMAT_R32G32B32A32_FLOAT};
    std::vector<VkBufferImageCopy> regions;
    regions.reserve(input.images.size());
    VkDeviceSize byte_count{};
    for (u32 layer{}; layer < input.layers; ++layer)
    {
        for (u32 mip{}; mip < input.mip_levels; ++mip)
        {
            const u32 width{std::max(input.width >> mip, 1u)};
            const u32 height{std::max(input.height >> mip, 1u)};
            if (byte_count > std::numeric_limits<VkDeviceSize>::max() - VkDeviceSize{width} * height * texel_size)
            {
                return std::unexpected{GpuError::bad_input};
            }
            regions.push_back({
                .bufferOffset = byte_count,
                .imageSubresource =
                    {
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .mipLevel = mip,
                        .baseArrayLayer = layer,
                        .layerCount = 1,
                    },
                .imageExtent = {.width = width, .height = height, .depth = 1},
            });
            byte_count += VkDeviceSize{width} * height * texel_size;
        }
    }

    const auto [staging_buffer, mapped]{resources.buffer(byte_count, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)};
    if (staging_buffer == VK_NULL_HANDLE || mapped == nullptr)
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    size_t index{};
    for (u32 layer{}; layer < input.layers; ++layer)
    {
        for (u32 mip{}; mip < input.mip_levels; ++mip, ++index)
        {
            const DirectX::Image &source{input.images[index]};
            const u32 width{std::max(input.width >> mip, 1u)};
            const u32 height{std::max(input.height >> mip, 1u)};
            DirectX::ScratchImage converted;
            const DirectX::Image *image{&source};
            if (source.format != staging_format)
            {
                if (FAILED(
                        DirectX::Convert(
                            source,
                            staging_format,
                            DirectX::TEX_FILTER_DEFAULT,
                            DirectX::TEX_THRESHOLD_DEFAULT,
                            converted)))
                {
                    log::error(log::Category::tools, "DirectXTex failed to convert an IBL input image");
                    return std::unexpected{GpuError::bad_input};
                }
                image = converted.GetImage(0, 0, 0);
            }
            const size_t row_size{size_t{width} * texel_size};
            for (u32 row{}; row < height; ++row)
            {
                std::memcpy(
                    mapped + regions[index].bufferOffset + size_t{row} * row_size,
                    image->pixels + size_t{row} * image->rowPitch,
                    row_size);
            }
        }
    }

    const bool cube_compatible{input.width == input.height && input.layers >= 6 && input.layers % 6 == 0};
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = cube_compatible ? VkImageCreateFlags{VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT} : VkImageCreateFlags{},
        .imageType = VK_IMAGE_TYPE_2D,
        .format = current.input_format,
        .extent = {.width = input.width, .height = input.height, .depth = 1},
        .mipLevels = input.mip_levels,
        .arrayLayers = input.layers,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    const VkImage image{resources.image(image_info)};
    if (image == VK_NULL_HANDLE)
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    image_barrier(
        command_buffer,
        image,
        input.mip_levels,
        input.layers,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT);
    ::vkCmdCopyBufferToImage(
        command_buffer,
        staging_buffer,
        image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        static_cast<u32>(regions.size()),
        regions.data());
    image_barrier(
        command_buffer,
        image,
        input.mip_levels,
        input.layers,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    return image;
}

[[nodiscard]] auto valid_dispatches(
    const Input *const input,
    const Output &output,
    const std::span<const Dispatch> dispatches) -> bool
{
    if (output.width == 0 || output.height == 0 || output.layers == 0 || output.mip_levels == 0 || dispatches.empty() ||
        output.mip_levels > max_mip_levels(output.width, output.height) ||
        output.layers > std::numeric_limits<u32>::max() / output.mip_levels ||
        (output.is_cubemap && (output.width != output.height || output.layers % 6 != 0)) ||
        (!output.is_cubemap && output.layers == 0))
    {
        return false;
    }
    if (input != nullptr && !valid_input(*input))
    {
        return false;
    }
    for (const Dispatch &dispatch : dispatches)
    {
        if (dispatch.output_mip >= output.mip_levels)
        {
            return false;
        }
        const u32 shader_index{std::to_underlying(dispatch.shader)};
        const bool shader_uses_input{dispatch.shader != Shader::brdf_lut};
        const bool shader_uses_cube{
            dispatch.shader == Shader::prefilter_diffuse || dispatch.shader == Shader::prefilter_specular};
        const u32 output_width{std::max(output.width >> dispatch.output_mip, 1u)};
        const u32 output_height{std::max(output.height >> dispatch.output_mip, 1u)};
        const u32 required_groups_x{1u + (output_width - 1u) / group_size};
        const u32 required_groups_y{1u + (output_height - 1u) / group_size};
        if (shader_index >= std::to_underlying(Shader::count) || shader_uses_input != (input != nullptr) ||
            dispatch.input_is_cube != shader_uses_cube || output.is_cubemap != (dispatch.shader != Shader::brdf_lut) ||
            dispatch.output_layer_count == 0 || dispatch.output_layer >= output.layers ||
            dispatch.output_layer_count > output.layers - dispatch.output_layer || dispatch.group_count_x == 0 ||
            dispatch.group_count_y == 0 || dispatch.group_count_z == 0 ||
            dispatch.constants.cube_map_out_size != output_width || dispatch.group_count_x != required_groups_x ||
            dispatch.group_count_y != required_groups_y || dispatch.group_count_z != dispatch.output_layer_count ||
            (dispatch.shader != Shader::equirectangular_to_cube_map && dispatch.constants.sample_count == 0) ||
            (dispatch.input_is_cube && dispatch.output_layer_count != 6) ||
            (dispatch.shader == Shader::equirectangular_to_cube_map &&
             (dispatch.output_layer_count != 6 || dispatch.constants.sample_count > 1)) ||
            (input != nullptr && dispatch.constants.cube_map_in_size != input->width) ||
            (input == nullptr && dispatch.constants.cube_map_in_size != 0))
        {
            return false;
        }
        if (input != nullptr)
        {
            const u32 required_layers{dispatch.input_is_cube ? 6u : 1u};
            if (dispatch.input_layer >= input->layers || required_layers > input->layers - dispatch.input_layer ||
                (dispatch.input_is_cube &&
                 (dispatch.input_layer % 6 != 0 || input->width != input->height || input->layers % 6 != 0)))
            {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] auto run_on(
    Context &current,
    const Input *const input,
    const Output &output,
    const std::span<const Dispatch> dispatches) -> std::expected<DirectX::ScratchImage, GpuError>
{
    if (output.width > current.max_image_size || output.height > current.max_image_size ||
        (input != nullptr && (input->width > current.max_image_size || input->height > current.max_image_size)))
    {
        log::error(log::Category::tools, "IBL input or output exceeds the Vulkan device's image limits");
        return std::unexpected{GpuError::bad_input};
    }
    RunResources resources{current};
    if (!succeeded(::vkResetCommandPool(current.device, current.command_pool, 0), "vkResetCommandPool"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    const VkCommandBufferAllocateInfo allocate_info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = current.command_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer command_buffer{VK_NULL_HANDLE};
    if (!succeeded(
            ::vkAllocateCommandBuffers(current.device, &allocate_info, &command_buffer), "vkAllocateCommandBuffers"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    const VkCommandBufferBeginInfo begin_info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    if (!succeeded(::vkBeginCommandBuffer(command_buffer, &begin_info), "vkBeginCommandBuffer"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }

    VkImage input_image{VK_NULL_HANDLE};
    if (input != nullptr)
    {
        const auto uploaded{upload_input(current, resources, command_buffer, *input)};
        if (!uploaded)
        {
            return std::unexpected{uploaded.error()};
        }
        input_image = *uploaded;
    }
    const VkImage output_image{resources.image({
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = output_format,
        .extent = {.width = output.width, .height = output.height, .depth = 1},
        .mipLevels = output.mip_levels,
        .arrayLayers = output.layers,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    })};
    if (output_image == VK_NULL_HANDLE)
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    image_barrier(
        command_buffer,
        output_image,
        output.mip_levels,
        output.layers,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_GENERAL,
        0,
        VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    for (const Dispatch &dispatch : dispatches)
    {
        const VkImageView output_view{resources.view(
            output_image,
            VK_IMAGE_VIEW_TYPE_2D_ARRAY,
            output_format,
            {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
             .baseMipLevel = dispatch.output_mip,
             .levelCount = 1,
             .baseArrayLayer = dispatch.output_layer,
             .layerCount = dispatch.output_layer_count})};
        if (output_view == VK_NULL_HANDLE)
        {
            return std::unexpected{GpuError::gpu_failure};
        }
        const VkDescriptorImageInfo output_info{
            .sampler = VK_NULL_HANDLE,
            .imageView = output_view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
        VkDescriptorImageInfo input_info{};
        const VkDescriptorImageInfo sampler_info{
            .sampler = current.sampler,
            .imageView = VK_NULL_HANDLE,
            .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        std::array<VkWriteDescriptorSet, 3> writes{};
        u32 write_count{};
        writes[write_count++] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstBinding = output_binding,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .pImageInfo = &output_info,
        };
        if (input != nullptr)
        {
            const bool cube_input{dispatch.input_is_cube};
            const VkImageView input_view{resources.view(
                input_image,
                cube_input ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D,
                current.input_format,
                {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                 .baseMipLevel = 0,
                 .levelCount = input->mip_levels,
                 .baseArrayLayer = dispatch.input_layer,
                 .layerCount = cube_input ? 6u : 1u})};
            if (input_view == VK_NULL_HANDLE)
            {
                return std::unexpected{GpuError::gpu_failure};
            }
            input_info = {
                .sampler = VK_NULL_HANDLE,
                .imageView = input_view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            };
            writes[write_count++] = {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstBinding = cube_input ? cube_map_binding : env_map_binding,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .pImageInfo = &input_info,
            };
            writes[write_count++] = {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstBinding = sampler_binding,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
                .pImageInfo = &sampler_info,
            };
        }
        const u32 pipeline_index{std::to_underlying(dispatch.shader)};
        ::vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, current.pipelines[pipeline_index]);
        ::vkCmdPushDescriptorSetKHR(
            command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, current.pipeline_layout, 0, write_count, writes.data());
        ::vkCmdPushConstants(
            command_buffer,
            current.pipeline_layout,
            VK_SHADER_STAGE_COMPUTE_BIT,
            0,
            sizeof(Constants),
            &dispatch.constants);
        ::vkCmdDispatch(command_buffer, dispatch.group_count_x, dispatch.group_count_y, dispatch.group_count_z);
    }

    std::vector<VkBufferImageCopy> regions;
    regions.reserve(size_t{output.layers} * output.mip_levels);
    VkDeviceSize readback_size{};
    for (u32 layer{}; layer < output.layers; ++layer)
    {
        for (u32 mip{}; mip < output.mip_levels; ++mip)
        {
            const u32 width{std::max(output.width >> mip, 1u)};
            const u32 height{std::max(output.height >> mip, 1u)};
            const VkDeviceSize region_size{VkDeviceSize{width} * height * 16u};
            if (readback_size > std::numeric_limits<VkDeviceSize>::max() - region_size)
            {
                return std::unexpected{GpuError::bad_input};
            }
            regions.push_back({
                .bufferOffset = readback_size,
                .imageSubresource =
                    {
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .mipLevel = mip,
                        .baseArrayLayer = layer,
                        .layerCount = 1,
                    },
                .imageExtent = {.width = width, .height = height, .depth = 1},
            });
            readback_size += region_size;
        }
    }
    const auto [readback_buffer, readback]{resources.buffer(readback_size, VK_BUFFER_USAGE_TRANSFER_DST_BIT)};
    if (readback_buffer == VK_NULL_HANDLE || readback == nullptr)
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    image_barrier(
        command_buffer,
        output_image,
        output.mip_levels,
        output.layers,
        VK_IMAGE_LAYOUT_GENERAL,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT,
        VK_ACCESS_TRANSFER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT);
    ::vkCmdCopyImageToBuffer(
        command_buffer,
        output_image,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        readback_buffer,
        static_cast<u32>(regions.size()),
        regions.data());
    const VkBufferMemoryBarrier host_barrier{
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = readback_buffer,
        .size = VK_WHOLE_SIZE,
    };
    ::vkCmdPipelineBarrier(
        command_buffer,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_HOST_BIT,
        0,
        0,
        nullptr,
        1,
        &host_barrier,
        0,
        nullptr);
    if (!succeeded(::vkEndCommandBuffer(command_buffer), "vkEndCommandBuffer"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    const VkSubmitInfo submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &command_buffer,
    };
    if (!succeeded(::vkQueueSubmit(current.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit") ||
        !succeeded(::vkQueueWaitIdle(current.queue), "vkQueueWaitIdle"))
    {
        return std::unexpected{GpuError::gpu_failure};
    }

    DirectX::ScratchImage result;
    const HRESULT initialized{
        output.is_cubemap
            ? result.InitializeCube(
                  DXGI_FORMAT_R32G32B32A32_FLOAT, output.width, output.height, output.layers / 6, output.mip_levels)
            : result.Initialize2D(
                  DXGI_FORMAT_R32G32B32A32_FLOAT, output.width, output.height, output.layers, output.mip_levels)};
    if (FAILED(initialized))
    {
        return std::unexpected{GpuError::gpu_failure};
    }
    for (u32 layer{}; layer < output.layers; ++layer)
    {
        for (u32 mip{}; mip < output.mip_levels; ++mip)
        {
            const VkBufferImageCopy &region{regions[size_t{layer} * output.mip_levels + mip]};
            const DirectX::Image &image{*result.GetImage(mip, layer, 0)};
            const size_t row_size{size_t{region.imageExtent.width} * 16};
            for (size_t row{}; row < image.height; ++row)
            {
                std::memcpy(
                    image.pixels + row * image.rowPitch, readback + region.bufferOffset + row * row_size, row_size);
            }
        }
    }
    return result;
}

}

auto run(const Input *const input, const Output &output, const std::span<const Dispatch> dispatches)
    -> std::expected<DirectX::ScratchImage, GpuError>
{
    const std::scoped_lock lock{context_mutex};
    if (!valid_dispatches(input, output, dispatches))
    {
        return std::unexpected{GpuError::bad_input};
    }
    const auto current{get_context()};
    if (!current)
    {
        return std::unexpected{current.error()};
    }
    if (output.layers > (*current)->max_array_layers ||
        (input != nullptr && input->layers > (*current)->max_array_layers))
    {
        return std::unexpected{GpuError::bad_input};
    }
    for (const Dispatch &dispatch : dispatches)
    {
        const std::array<u32, 3> group_counts{dispatch.group_count_x, dispatch.group_count_y, dispatch.group_count_z};
        for (size_t dimension{}; dimension < group_counts.size(); ++dimension)
        {
            if (group_counts[dimension] > (*current)->max_workgroup_count[dimension])
            {
                return std::unexpected{GpuError::bad_input};
            }
        }
    }

    auto result{run_on(**current, input, output, dispatches)};
    if (!result && result.error() == GpuError::gpu_failure)
    {
        destroy_context(**current);
        context.reset();
        creation_failed = false;
    }
    return result;
}

auto validation_message_count() -> u32
{
    return validation_messages.load(std::memory_order_relaxed);
}

auto shutdown() -> void
{
    const std::scoped_lock lock{context_mutex};
    if (context)
    {
        destroy_context(*context);
        context.reset();
    }
    creation_failed = false;
}

}
