// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanPostProcess.h"

#include "Utilities/Vector.h"
#include "VulkanCore.h"
#include "VulkanGPass.h"
#include "VulkanHelpers.h"
#include "VulkanResources.h"
#include "VulkanShaders.h"

namespace primal::graphics::vulkan::post_process
{
namespace
{

// The registers of the post-process's set-0 parameters (PostProcess.hlsl): b0 GlobalData, b1 ShaderParams,
// s0 PointSampler, s1 LinearSampler.
struct PostProcessRegister
{
    enum : u32
    {
        global_shader_data = 0, // b0
        shader_params = 1,      // b1
        point_sampler = 0,      // s0
        linear_sampler = 1,     // s1
    };
};

// D3D12's root constants (ShaderConstants in PostProcess.hlsl): written to the frame's constant buffer and bound as a
// root CBV, since Vulkan has no root constants.
struct ShaderConstants
{
    u32 gpass_main_buffer_index;
    u32 gpass_depth_buffer_index;
};

vkx::RootSignature fx_root_sig{};

// D3D12 makes one pipeline for its fixed back buffer format. Here the swapchain's format depends on the window
// system, so there is one pipeline per format seen so far (normally just one).
struct FormatPipeline
{
    VkFormat format{VK_FORMAT_UNDEFINED};
    VkPipeline pipeline{VK_NULL_HANDLE};
};

utl::vector<FormatPipeline> fx_pipelines;

auto create_fx_root_signature() -> bool
{
    assert(!fx_root_sig.is_valid());
    using parameter = vkx::RootParameter;
    using reg = PostProcessRegister;
    constexpr VkShaderStageFlags pixel{VK_SHADER_STAGE_FRAGMENT_BIT};
    const parameter parameters[]{
        parameter::cbv(reg::global_shader_data, pixel),
        parameter::cbv(reg::shader_params, pixel),
        // The static samplers are immutable in the layout, so they are not pushed.
        parameter::sampler(vkx::StaticSampler::point, reg::point_sampler, pixel),
        parameter::sampler(vkx::StaticSampler::linear, reg::linear_sampler, pixel),
    };
    fx_root_sig = vkx::create_root_signature(
        &parameters[0], static_cast<u32>(std::size(parameters)), "Post-process root signature");
    return fx_root_sig.is_valid();
}

auto create_fx_pipeline(const VkFormat format) -> VkPipeline
{
    vkx::GraphicsPipelineDesc desc{};
    desc.layout = fx_root_sig.layout;
    desc.vs = shaders::get_engine_shader(shaders::EngineShader::fullscreen_triangle_vs);
    desc.ps = shaders::get_engine_shader(shaders::EngineShader::post_process_ps);
    desc.rasterizer = vkx::rasterizer_state.no_cull;
    desc.render_target_formats[0] = format;
    desc.render_target_count = 1;
    return vkx::create_graphics_pipeline(desc, "Post-process pipeline");
}

auto get_fx_pipeline(const VkFormat format) -> VkPipeline
{
    for (const FormatPipeline &entry : fx_pipelines)
    {
        if (entry.format == format)
        {
            return entry.pipeline;
        }
    }

    const VkPipeline pipeline{create_fx_pipeline(format)};
    if (!pipeline)
    {
        log::error(log::Category::vulkan, "The post-process pipeline for the swapchain format could not be created.");
        return VK_NULL_HANDLE;
    }

    fx_pipelines.emplace_back(FormatPipeline{.format = format, .pipeline = pipeline});
    return pipeline;
}

auto release_pipelines() -> void
{
    for (const FormatPipeline &entry : fx_pipelines)
    {
        core::deferred_release(entry.pipeline);
    }
    fx_pipelines.clear();
}

}

auto initialize() -> bool
{
    return create_fx_root_signature();
}

auto shutdown() -> void
{
    release_pipelines();
    vkx::release(fx_root_sig);
    fx_root_sig = {};
}

auto reload() -> bool
{
    // The byte code the old pipelines were made from is gone: make them again from the current engine shaders.
    bool rebuilt{true};
    for (FormatPipeline &entry : fx_pipelines)
    {
        const VkPipeline replacement{create_fx_pipeline(entry.format)};
        if (!replacement)
        {
            rebuilt = false;
            continue;
        }

        core::deferred_release(entry.pipeline);
        entry.pipeline = replacement;
    }
    return rebuilt;
}

auto record(
    VkCommandBuffer cmd,
    const VulkanFrameInfo &vulkan_info,
    const VkImageView target_view,
    const VkFormat target_format) -> void
{
    const VkPipeline pipeline{get_fx_pipeline(target_format)};
    if (!pipeline)
    {
        return;
    }

    ConstantBuffer &cbuffer{core::cbuffer()};
    ShaderConstants *const constants{cbuffer.allocate<ShaderConstants>()};
    if (!constants)
    {
        return;
    }
    constants->gpass_main_buffer_index = gpass::main_buffer(vulkan_info).srv().index;
    constants->gpass_depth_buffer_index = gpass::depth_buffer(vulkan_info).srv().index;

    using reg = PostProcessRegister;
    vkx::RootDescriptors root{};
    root.cbv(reg::global_shader_data, vulkan_info.global_shader_data);
    root.cbv(reg::shader_params, cbuffer.range(constants));

    VkRenderingAttachmentInfo color_attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color_attachment.imageView = target_view;
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    // NOTE: the target doesn't need to be cleared, because each pixel will be overwritten by pixels from the gpass
    // main buffer. We also don't need a depth buffer.
    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {
        .offset = {.x = 0, .y = 0},
        .extent = {.width = vulkan_info.surface_width, .height = vulkan_info.surface_height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color_attachment;

    ::vkCmdBeginRendering(cmd, &rendering);
    ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkx::bind_resource_heap(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fx_root_sig);
    root.push(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fx_root_sig);
    vkx::set_viewport(cmd, vulkan_info.surface_width, vulkan_info.surface_height);
    ::vkCmdDraw(cmd, 3, 1, 0, 0);
    ::vkCmdEndRendering(cmd);
}

}
