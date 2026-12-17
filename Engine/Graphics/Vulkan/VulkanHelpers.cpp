// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanHelpers.h"

#include "VulkanCore.h"
#include "VulkanResources.h"

#include <mutex>
#include <unordered_map>

namespace primal::graphics::vulkan::vkx
{
//// BARRIERS /////////////////////////////////////////////////////////////////////////////////////
auto VulkanBarrier::add(
    VkImage image,
    VkImageAspectFlags aspect,
    const ResourceState &before,
    const ResourceState &after,
    u32 base_mip,
    u32 mip_count) -> void
{
    assert(image);
    if (_image_count >= max_barriers)
    {
        log::error(
            log::Category::vulkan, "The barrier batch is full ({} barriers): the transition is missing.", max_barriers);
        return;
    }

    VkImageMemoryBarrier2 &barrier{_image_barriers[_image_count++]};
    barrier = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = before.stage;
    barrier.srcAccessMask = before.access;
    barrier.dstStageMask = after.stage;
    barrier.dstAccessMask = after.access;
    barrier.oldLayout = before.layout;
    barrier.newLayout = after.layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {
        .aspectMask = aspect,
        .baseMipLevel = base_mip,
        .levelCount = mip_count,
        .baseArrayLayer = 0,
        .layerCount = VK_REMAINING_ARRAY_LAYERS};
}

auto VulkanBarrier::add(VkBuffer buffer, const ResourceState &before, const ResourceState &after, u64 offset, u64 size)
    -> void
{
    assert(buffer);
    if (_buffer_count >= max_barriers)
    {
        log::error(
            log::Category::vulkan, "The barrier batch is full ({} barriers): the transition is missing.", max_barriers);
        return;
    }

    VkBufferMemoryBarrier2 &barrier{_buffer_barriers[_buffer_count++]};
    barrier = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
    barrier.srcStageMask = before.stage;
    barrier.srcAccessMask = before.access;
    barrier.dstStageMask = after.stage;
    barrier.dstAccessMask = after.access;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.offset = offset;
    barrier.size = size;
}

auto VulkanBarrier::apply(VkCommandBuffer cmd) -> void
{
    assert(_image_count || _buffer_count);
    VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = _image_count;
    dependency.pImageMemoryBarriers = &_image_barriers[0];
    dependency.bufferMemoryBarrierCount = _buffer_count;
    dependency.pBufferMemoryBarriers = &_buffer_barriers[0];
    ::vkCmdPipelineBarrier2(cmd, &dependency);
    _image_count = 0;
    _buffer_count = 0;
}

auto transition_image(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageAspectFlags aspect,
    const ResourceState &before,
    const ResourceState &after,
    u32 base_mip,
    u32 mip_count) -> void
{
    VulkanBarrier barrier{};
    barrier.add(image, aspect, before, after, base_mip, mip_count);
    barrier.apply(cmd);
}

//// ROOT SIGNATURES //////////////////////////////////////////////////////////////////////////////
auto create_root_signature(const RootParameter *parameters, u32 count, [[maybe_unused]] const char *name)
    -> RootSignature
{
    assert(count <= max_root_parameters);
    assert(!count || parameters);
    const VkDevice device{core::device()};
    assert(device);

    // Every set 0 binding counts against the device's push descriptor limit.
    if (count > core::max_push_descriptors())
    {
        log::error(
            log::Category::vulkan,
            "A root signature with {} parameters is over the device's push descriptor limit ({}).",
            count,
            core::max_push_descriptors());
        return {};
    }

    VkDescriptorSetLayoutBinding bindings[max_root_parameters]{};
    // The immutable samplers: the sampler objects have to stay valid while the layout is used (the core's static
    // samplers do), and the implementation copies the handles when the layout is made.
    VkSampler samplers[max_root_parameters]{};
    for (u32 i{0}; i < count; ++i)
    {
        const RootParameter &parameter{parameters[i]};
        assert(parameter.type != VK_DESCRIPTOR_TYPE_MAX_ENUM && parameter.binding != u32_invalid_id);
        VkDescriptorSetLayoutBinding &binding{bindings[i]};
        binding.binding = parameter.binding;
        binding.descriptorType = parameter.type;
        binding.descriptorCount = 1;
        binding.stageFlags = parameter.stages;
        if (parameter.type == VK_DESCRIPTOR_TYPE_SAMPLER)
        {
            samplers[i] = core::static_sampler(parameter.sampler_type);
            assert(samplers[i]);
            binding.pImmutableSamplers = &samplers[i];
        }
    }

    RootSignature signature{};

    VkDescriptorSetLayoutCreateInfo set_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    set_info.bindingCount = count;
    set_info.pBindings = &bindings[0];
    if (!VK_CALL(::vkCreateDescriptorSetLayout(device, &set_info, nullptr, &signature.root_set_layout)))
    {
        return {};
    }
    vkx::set_name(signature.root_set_layout, name);

    const VkDescriptorSetLayout set_layouts[]{signature.root_set_layout, core::srv_heap().set_layout()};
    static_assert(root_descriptor_set == 0 && resource_heap_set == 1);
    assert(set_layouts[1]);

    VkPipelineLayoutCreateInfo layout_info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout_info.setLayoutCount = static_cast<u32>(std::size(set_layouts));
    layout_info.pSetLayouts = &set_layouts[0];
    if (!VK_CALL(::vkCreatePipelineLayout(device, &layout_info, nullptr, &signature.layout)))
    {
        core::deferred_release(signature.root_set_layout);
        return {};
    }
    vkx::set_name(signature.layout, name);

    return signature;
}

auto release(const RootSignature &signature) -> void
{
    core::deferred_release(signature.layout);
    core::deferred_release(signature.root_set_layout);
}

auto RootDescriptors::add(VkDescriptorType type, u32 binding, const BufferRange &range) -> void
{
    assert(range.is_valid());
    assert(_count < max_root_parameters);
    if (_count >= max_root_parameters)
    {
        return;
    }

    VkDescriptorBufferInfo &buffer{_buffers[_count]};
    buffer.buffer = range.buffer;
    buffer.offset = range.offset;
    buffer.range = range.size;

    VkWriteDescriptorSet &write{_writes[_count]};
    write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstBinding = binding;
    write.descriptorCount = 1;
    write.descriptorType = type;
    write.pBufferInfo = &buffer;
    ++_count;
}

auto RootDescriptors::push(VkCommandBuffer cmd, VkPipelineBindPoint bind_point, const RootSignature &signature) -> void
{
    assert(signature.is_valid());
    if (_count)
    {
        ::vkCmdPushDescriptorSetKHR(cmd, bind_point, signature.layout, root_descriptor_set, _count, &_writes[0]);
    }
    _count = 0;
}

auto bind_resource_heap(VkCommandBuffer cmd, VkPipelineBindPoint bind_point, const RootSignature &signature) -> void
{
    assert(signature.is_valid());
    const VkDescriptorSet set{core::srv_heap().set()};
    assert(set);
    ::vkCmdBindDescriptorSets(cmd, bind_point, signature.layout, resource_heap_set, 1, &set, 0, nullptr);
}

namespace
{

// The cached layouts, one per material type and shader flags (the D3D12 root signature cache's counterpart).
std::mutex root_signature_mutex;
std::unordered_map<u64, RootSignature> root_signatures;

}

// The set-0 parameters of the opaque material: the nine root parameters and the three static samplers. The
// register numbers are the ones the binding contract gives them (Graphics/Shaders/ShaderBindings.h).
auto opaque_root_parameters(const ShaderFlags::Flags flags) -> std::array<RootParameter, opaque_parameter_count>
{
    // The D3D12 root signature's visibility rules (D3D12Content.cpp): the vertex data is read by the vertex
    // stage, the material and the lights by the fragment stage.
    VkShaderStageFlags buffer_visibility{VK_SHADER_STAGE_ALL};
    VkShaderStageFlags data_visibility{VK_SHADER_STAGE_ALL};
    if (flags & ShaderFlags::vertex)
    {
        buffer_visibility = VK_SHADER_STAGE_VERTEX_BIT;
        data_visibility = VK_SHADER_STAGE_VERTEX_BIT;
    }
    if (flags & (ShaderFlags::pixel | ShaderFlags::compute))
    {
        data_visibility = VK_SHADER_STAGE_ALL;
    }

    std::array<RootParameter, opaque_parameter_count> out{};

    using params = OpaqueRootParameter;
    out[params::global_shader_data] = RootParameter::cbv(0, VK_SHADER_STAGE_ALL);          // b0
    out[params::per_object_data] = RootParameter::cbv(1, data_visibility);                 // b1
    out[params::position_buffer] = RootParameter::srv(0, buffer_visibility);               // t0
    out[params::element_buffer] = RootParameter::srv(1, buffer_visibility);                // t1
    out[params::material_data] = RootParameter::srv(2, VK_SHADER_STAGE_FRAGMENT_BIT);      // t2
    out[params::directional_lights] = RootParameter::srv(3, VK_SHADER_STAGE_FRAGMENT_BIT); // t3
    out[params::cullable_lights] = RootParameter::srv(4, VK_SHADER_STAGE_FRAGMENT_BIT);    // t4
    out[params::light_grid] = RootParameter::srv(5, VK_SHADER_STAGE_FRAGMENT_BIT);         // t5
    out[params::light_index_list] = RootParameter::srv(6, VK_SHADER_STAGE_FRAGMENT_BIT);   // t6

    // The three static samplers. They are immutable in the layout, so they are not pushed.
    out[params::count + 0] = RootParameter::sampler(StaticSampler::point, 0, VK_SHADER_STAGE_FRAGMENT_BIT);
    out[params::count + 1] = RootParameter::sampler(StaticSampler::linear, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
    out[params::count + 2] = RootParameter::sampler(StaticSampler::anisotropic, 2, VK_SHADER_STAGE_FRAGMENT_BIT);

    return out;
}

auto root_signature(const MaterialType::Type type, const ShaderFlags::Flags flags) -> const RootSignature *
{
    const u64 key{(static_cast<u64>(type) << 32) | flags};

    std::scoped_lock const lock{root_signature_mutex};
    auto const pair = root_signatures.find(key);
    if (pair != root_signatures.end())
    {
        return &pair->second;
    }

    std::array<RootParameter, opaque_parameter_count> parameters{};
    u32 count{0};
    switch (type)
    {
        case MaterialType::opaque:
            parameters = opaque_root_parameters(flags);
            count = opaque_parameter_count;
            break;
        default:
            log::error(
                log::Category::vulkan,
                "The Vulkan backend has no root signature for the material type {}.",
                static_cast<u32>(type));
            return nullptr;
    }

    RootSignature signature{create_root_signature(&parameters[0], count, "Opaque root signature")};
    if (!signature.is_valid())
    {
        return nullptr;
    }

    return &root_signatures.emplace(key, signature).first->second;
}

auto release_root_signatures() -> void
{
    std::scoped_lock const lock{root_signature_mutex};
    for (auto &[key, signature] : root_signatures)
    {
        release(signature);
    }
    root_signatures.clear();
}

//// PIPELINES //////////////////////////////////////////////////////////////////////////////////
// A shader module from the SPIR-V byte code. The caller destroys it (the content layer keeps the material's
// modules, a pipeline destroys the ones it made).
auto create_shader_module(VkDevice device, const ShaderBytecode &shader) -> VkShaderModule
{
    assert(shader.is_valid() && (shader.size & 3) == 0);
    VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = shader.size;
    info.pCode = shader.code;
    VkShaderModule module{VK_NULL_HANDLE};
    if (!VK_CALL(::vkCreateShaderModule(device, &info, nullptr, &module)))
    {
        return VK_NULL_HANDLE;
    }
    return module;
}

auto create_graphics_pipeline(const GraphicsPipelineDesc &desc, [[maybe_unused]] const char *name) -> VkPipeline
{
    const VkDevice device{core::device()};
    assert(device && desc.layout && desc.vs.is_valid());
    assert(desc.render_target_count <= GraphicsPipelineDesc::max_render_targets);

    VkShaderModule modules[2]{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    u32 stage_count{0};
    const auto add_stage = [&](const ShaderBytecode &shader, VkShaderStageFlagBits stage)
    {
        if (!shader.is_valid())
        {
            return;
        }
        modules[stage_count] = create_shader_module(device, shader);
        VkPipelineShaderStageCreateInfo &info{stages[stage_count]};
        info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        info.stage = stage;
        info.module = modules[stage_count];
        info.pName = shader.entry_point;
        ++stage_count;
    };
    add_stage(desc.vs, VK_SHADER_STAGE_VERTEX_BIT);
    add_stage(desc.ps, VK_SHADER_STAGE_FRAGMENT_BIT);

    // Vertex data comes from structured buffers (vertex pulling), like the D3D12 shaders.
    const VkPipelineVertexInputStateCreateInfo vertex_input{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};

    VkPipelineInputAssemblyStateCreateInfo input_assembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    input_assembly.topology = desc.topology;

    VkPipelineViewportStateCreateInfo viewport{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;

    VkPipelineMultisampleStateCreateInfo multisample{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = desc.samples;

    VkPipelineColorBlendAttachmentState blend_attachments[GraphicsPipelineDesc::max_render_targets]{};
    for (u32 i{0}; i < desc.render_target_count; ++i)
    {
        blend_attachments[i] = desc.blend;
    }
    VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = desc.render_target_count;
    blend.pAttachments = &blend_attachments[0];

    constexpr VkDynamicState dynamic_states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<u32>(std::size(dynamic_states));
    dynamic.pDynamicStates = &dynamic_states[0];

    VkPipelineRenderingCreateInfo rendering{.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = desc.render_target_count;
    rendering.pColorAttachmentFormats = &desc.render_target_formats[0];
    rendering.depthAttachmentFormat = desc.depth_format;

    VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.pNext = &rendering;
    info.stageCount = stage_count;
    info.pStages = &stages[0];
    info.pVertexInputState = &vertex_input;
    info.pInputAssemblyState = &input_assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &desc.rasterizer;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &desc.depth_stencil;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = desc.layout;

    VkPipeline pipeline{VK_NULL_HANDLE};
    // TODO: pipeline cache.
    const bool created{VK_CALL(::vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline))};
    for (u32 i{0}; i < stage_count; ++i)
    {
        ::vkDestroyShaderModule(device, modules[i], nullptr);
    }
    if (!created)
    {
        log::error(log::Category::vulkan, "The graphics pipeline {} could not be created.", name);
        return VK_NULL_HANDLE;
    }
    vkx::set_name(pipeline, name);
    return pipeline;
}

auto create_compute_pipeline(VkPipelineLayout layout, const ShaderBytecode &cs, [[maybe_unused]] const char *name)
    -> VkPipeline
{
    const VkDevice device{core::device()};
    assert(device && layout && cs.is_valid());

    VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = create_shader_module(device, cs);
    info.stage.pName = cs.entry_point;
    info.layout = layout;

    VkPipeline pipeline{VK_NULL_HANDLE};
    const bool created{VK_CALL(::vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline))};
    ::vkDestroyShaderModule(device, info.stage.module, nullptr);
    if (!created)
    {
        log::error(log::Category::vulkan, "The compute pipeline {} could not be created.", name);
        return VK_NULL_HANDLE;
    }
    vkx::set_name(pipeline, name);
    return pipeline;
}

auto set_viewport(VkCommandBuffer cmd, u32 width, u32 height) -> void
{
    const VkViewport viewport{
        .x = 0.f,
        .y = static_cast<f32>(height),
        .width = static_cast<f32>(width),
        .height = -static_cast<f32>(height),
        .minDepth = 0.f,
        .maxDepth = 1.f};
    const VkRect2D scissor{.offset = {.x = 0, .y = 0}, .extent = {.width = width, .height = height}};
    ::vkCmdSetViewport(cmd, 0, 1, &viewport);
    ::vkCmdSetScissor(cmd, 0, 1, &scissor);
}

//// NAMES //////////////////////////////////////////////////////////////////////////////////////
auto set_object_name(const VkObjectType type, const u64 object, const char *const name) -> void
{
    core::set_name(type, object, std::string{name});
}

//// FORMATS ////////////////////////////////////////////////////////////////////////////////////
auto dxgi_format_info(u32 dxgi_format) -> FormatInfo
{
    // DXGI_FORMAT values (dxgiformat.h). Only formats that textures use, or are likely to use.
    switch (dxgi_format)
    {
        // R32G32B32A32_FLOAT (IBL cube maps)
        case 2: return {.format = VK_FORMAT_R32G32B32A32_SFLOAT, .block_width = 1, .block_height = 1, .block_size = 16};
        // R32G32B32_FLOAT
        case 6: return {.format = VK_FORMAT_R32G32B32_SFLOAT, .block_width = 1, .block_height = 1, .block_size = 12};
        // R16G16B16A16_FLOAT
        case 10: return {.format = VK_FORMAT_R16G16B16A16_SFLOAT, .block_width = 1, .block_height = 1, .block_size = 8};
        // R16G16B16A16_UNORM
        case 11: return {.format = VK_FORMAT_R16G16B16A16_UNORM, .block_width = 1, .block_height = 1, .block_size = 8};
        // R32G32_FLOAT
        case 16: return {.format = VK_FORMAT_R32G32_SFLOAT, .block_width = 1, .block_height = 1, .block_size = 8};
        case 24:
            return {
                .format = VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                .block_width = 1,
                .block_height = 1,
                .block_size = 4}; // R10G10B10A2_UNORM (R in the low bits)
        case 26:
            return {
                .format = VK_FORMAT_B10G11R11_UFLOAT_PACK32,
                .block_width = 1,
                .block_height = 1,
                .block_size = 4}; // R11G11B10_FLOAT (R in the low bits)
        // R8G8B8A8_UNORM
        case 28: return {.format = VK_FORMAT_R8G8B8A8_UNORM, .block_width = 1, .block_height = 1, .block_size = 4};
        // R8G8B8A8_UNORM_SRGB
        case 29: return {.format = VK_FORMAT_R8G8B8A8_SRGB, .block_width = 1, .block_height = 1, .block_size = 4};
        // R16G16_FLOAT (BRDF LUT)
        case 34: return {.format = VK_FORMAT_R16G16_SFLOAT, .block_width = 1, .block_height = 1, .block_size = 4};
        // R16G16_UNORM
        case 35: return {.format = VK_FORMAT_R16G16_UNORM, .block_width = 1, .block_height = 1, .block_size = 4};
        // R32_FLOAT
        case 41: return {.format = VK_FORMAT_R32_SFLOAT, .block_width = 1, .block_height = 1, .block_size = 4};
        // R8G8_UNORM
        case 49: return {.format = VK_FORMAT_R8G8_UNORM, .block_width = 1, .block_height = 1, .block_size = 2};
        // R16_FLOAT
        case 54: return {.format = VK_FORMAT_R16_SFLOAT, .block_width = 1, .block_height = 1, .block_size = 2};
        // R16_UNORM
        case 56: return {.format = VK_FORMAT_R16_UNORM, .block_width = 1, .block_height = 1, .block_size = 2};
        // R8_UNORM
        case 61: return {.format = VK_FORMAT_R8_UNORM, .block_width = 1, .block_height = 1, .block_size = 1};
        case 71:
            return {
                .format = VK_FORMAT_BC1_RGBA_UNORM_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 8}; // BC1_UNORM
        case 72:
            return {
                .format = VK_FORMAT_BC1_RGBA_SRGB_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 8}; // BC1_UNORM_SRGB
        case 74:
            return {
                .format = VK_FORMAT_BC2_UNORM_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 16}; // BC2_UNORM
        // BC2_UNORM_SRGB
        case 75: return {.format = VK_FORMAT_BC2_SRGB_BLOCK, .block_width = 4, .block_height = 4, .block_size = 16};
        case 77:
            return {
                .format = VK_FORMAT_BC3_UNORM_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 16}; // BC3_UNORM
        // BC3_UNORM_SRGB
        case 78: return {.format = VK_FORMAT_BC3_SRGB_BLOCK, .block_width = 4, .block_height = 4, .block_size = 16};
        case 80:
            return {
                .format = VK_FORMAT_BC4_UNORM_BLOCK, .block_width = 4, .block_height = 4, .block_size = 8}; // BC4_UNORM
        case 81:
            return {
                .format = VK_FORMAT_BC4_SNORM_BLOCK, .block_width = 4, .block_height = 4, .block_size = 8}; // BC4_SNORM
        case 83:
            return {
                .format = VK_FORMAT_BC5_UNORM_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 16}; // BC5_UNORM
        case 84:
            return {
                .format = VK_FORMAT_BC5_SNORM_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 16}; // BC5_SNORM
        // B8G8R8A8_UNORM
        case 87: return {.format = VK_FORMAT_B8G8R8A8_UNORM, .block_width = 1, .block_height = 1, .block_size = 4};
        // B8G8R8A8_UNORM_SRGB
        case 91: return {.format = VK_FORMAT_B8G8R8A8_SRGB, .block_width = 1, .block_height = 1, .block_size = 4};
        case 95:
            return {
                .format = VK_FORMAT_BC6H_UFLOAT_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 16}; // BC6H_UF16
        case 96:
            return {
                .format = VK_FORMAT_BC6H_SFLOAT_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 16}; // BC6H_SF16
        case 98:
            return {
                .format = VK_FORMAT_BC7_UNORM_BLOCK,
                .block_width = 4,
                .block_height = 4,
                .block_size = 16}; // BC7_UNORM
        // BC7_UNORM_SRGB
        case 99: return {.format = VK_FORMAT_BC7_SRGB_BLOCK, .block_width = 4, .block_height = 4, .block_size = 16};
        default: return {};
    }
}

}
