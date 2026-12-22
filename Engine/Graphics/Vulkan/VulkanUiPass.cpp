// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanUiPass.h"

#include "Graphics/Shaders/SharedTypes.h"
#include "Graphics/UiDrawData.h"
#include "Utilities/Vector.h"
#include "VulkanContent.h"
#include "VulkanCore.h"
#include "VulkanHelpers.h"
#include "VulkanResources.h"
#include "VulkanShaders.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace primal::graphics::vulkan::ui_pass
{
namespace
{

// The registers of the UI pass's set-0 parameters (UiPass.hlsl): b0 UiParams, t0 UiVertices, t1 UiIndices,
// s0 LinearSampler.
struct UiPassRegister
{
    enum : u32
    {
        ui_params = 0,      // b0
        ui_vertices = 0,    // t0
        ui_indices = 1,     // t1
        linear_sampler = 0, // s0
    };
};

vkx::RootSignature ui_root_sig{};

// One pipeline per render target format: the swapchain's format is the window system's, the offscreen target's is
// RGBA16F (like the post-process).
struct FormatPipeline
{
    VkFormat format{VK_FORMAT_UNDEFINED};
    VkPipeline pipeline{VK_NULL_HANDLE};
};

utl::vector<FormatPipeline> ui_pipelines;

constexpr auto aligned(const u64 bytes) -> u64
{
    constexpr u64 alignment{ConstantBuffer::alignment};
    return (bytes + alignment - 1) & ~(alignment - 1);
}

// The index data is read in 4-byte words: an odd count gets one more index of room.
constexpr auto index_bytes(const u64 count) -> u64
{
    return ((count + 1) & ~u64{1}) * sizeof(ui_index);
}

auto create_ui_root_signature() -> bool
{
    assert(!ui_root_sig.is_valid());
    using parameter = vkx::RootParameter;
    using reg = UiPassRegister;
    constexpr VkShaderStageFlags vertex{VK_SHADER_STAGE_VERTEX_BIT};
    constexpr VkShaderStageFlags vertex_pixel{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT};
    const parameter parameters[]{
        parameter::cbv(reg::ui_params, vertex_pixel),
        parameter::srv(reg::ui_vertices, vertex),
        parameter::srv(reg::ui_indices, vertex),
        // The static sampler is immutable in the layout, so it is not pushed.
        parameter::sampler(vkx::StaticSampler::linear, reg::linear_sampler, VK_SHADER_STAGE_FRAGMENT_BIT),
    };
    ui_root_sig =
        vkx::create_root_signature(&parameters[0], static_cast<u32>(std::size(parameters)), "UI pass root signature");
    return ui_root_sig.is_valid();
}

auto create_ui_pipeline(const VkFormat format) -> VkPipeline
{
    vkx::GraphicsPipelineDesc desc{};
    desc.layout = ui_root_sig.layout;
    desc.vs = shaders::get_engine_shader(shaders::EngineShader::ui_pass_vs);
    desc.ps = shaders::get_engine_shader(shaders::EngineShader::ui_pass_ps);
    desc.rasterizer = vkx::rasterizer_state.no_cull;
    desc.blend = vkx::blend_state.alpha_blend;
    desc.render_target_formats[0] = format;
    desc.render_target_count = 1;
    return vkx::create_graphics_pipeline(desc, "UI pass pipeline");
}

auto get_ui_pipeline(const VkFormat format) -> VkPipeline
{
    for (const FormatPipeline &entry : ui_pipelines)
    {
        if (entry.format == format)
        {
            return entry.pipeline;
        }
    }

    const VkPipeline pipeline{create_ui_pipeline(format)};
    if (!pipeline)
    {
        log::error(log::Category::vulkan, "The UI pass pipeline for the target format could not be created.");
        return VK_NULL_HANDLE;
    }

    ui_pipelines.emplace_back(FormatPipeline{.format = format, .pipeline = pipeline});
    return pipeline;
}

auto release_pipelines() -> void
{
    for (const FormatPipeline &entry : ui_pipelines)
    {
        core::deferred_release(entry.pipeline);
    }
    ui_pipelines.clear();
}

// The command's clip rectangle in the surface's pixels, clamped to it; false when nothing of it is left.
auto scissor_of(const math::v4 &clip, const math::v2 &origin, const u32 width, const u32 height, VkRect2D &rect) -> bool
{
    const f32 left{std::max(clip.x - origin.x, 0.f)};
    const f32 top{std::max(clip.y - origin.y, 0.f)};
    const f32 right{std::min(clip.z - origin.x, static_cast<f32>(width))};
    const f32 bottom{std::min(clip.w - origin.y, static_cast<f32>(height))};
    if (right <= left || bottom <= top)
    {
        return false;
    }
    rect.offset = {.x = static_cast<s32>(left), .y = static_cast<s32>(top)};
    rect.extent = {.width = static_cast<u32>(right - left), .height = static_cast<u32>(bottom - top)};
    return rect.extent.width > 0 && rect.extent.height > 0;
}

}

auto initialize() -> bool
{
    return create_ui_root_signature();
}

auto shutdown() -> void
{
    release_pipelines();
    vkx::release(ui_root_sig);
    ui_root_sig = {};
}

auto reload() -> bool
{
    // The byte code the old pipelines were made from is gone: make them again from the current engine shaders.
    bool rebuilt{true};
    for (FormatPipeline &entry : ui_pipelines)
    {
        const VkPipeline replacement{create_ui_pipeline(entry.format)};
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

auto frame_bytes(const UiDrawData *const ui) -> u64
{
    if (!ui)
    {
        return 0;
    }
    u64 bytes{0};
    for (const UiDrawList &list : ui->lists)
    {
        bytes += aligned(list.vertices.size_bytes()) + aligned(index_bytes(list.indices.size())) +
                 list.commands.size() * aligned(sizeof(hlsl::UiPassConstants));
    }
    return bytes;
}

auto record(
    const VkCommandBuffer cmd,
    const UiDrawData &ui,
    const VulkanFrameInfo &info,
    const VkImageView target_view,
    const VkFormat target_format) -> void
{
    if (ui.lists.empty() || info.surface_width == 0 || info.surface_height == 0)
    {
        return;
    }
    const VkPipeline pipeline{get_ui_pipeline(target_format)};
    if (!pipeline)
    {
        return;
    }

    const u32 width{info.surface_width};
    const u32 height{info.surface_height};
    const math::v2 origin{ui.display_position};
    const math::v2 size{
        .x = ui.display_size.x > 0.f ? ui.display_size.x : static_cast<f32>(width),
        .y = ui.display_size.y > 0.f ? ui.display_size.y : static_cast<f32>(height)};
    // Pixels to clip space: x from left to right, y from top (+1) to bottom (-1). The same on both backends, because
    // the viewport's height is negative.
    const math::v2 scale{.x = 2.f / size.x, .y = -2.f / size.y};
    const math::v2 translate{.x = -1.f - origin.x * scale.x, .y = 1.f - origin.y * scale.y};

    VkRenderingAttachmentInfo color_attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color_attachment.imageView = target_view;
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {.offset = {.x = 0, .y = 0}, .extent = {.width = width, .height = height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color_attachment;

    ::vkCmdBeginRendering(cmd, &rendering);
    vkx::set_viewport(cmd, width, height);
    vkx::bind_resource_heap(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_root_sig);
    ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

    ConstantBuffer &cbuffer{core::cbuffer()};
    for (const UiDrawList &list : ui.lists)
    {
        if (list.commands.empty() || list.vertices.empty() || list.indices.empty())
        {
            continue;
        }

        const u64 vertex_size{list.vertices.size_bytes()};
        const u64 index_size{index_bytes(list.indices.size())};
        u8 *const vertices{cbuffer.allocate(static_cast<u32>(vertex_size))};
        u8 *const indices{cbuffer.allocate(static_cast<u32>(index_size))};
        assert(vertices && indices);
        if (!vertices || !indices)
        {
            break;
        }
        std::memcpy(vertices, list.vertices.data(), vertex_size);
        std::memcpy(indices, list.indices.data(), list.indices.size_bytes());
        if (index_size > list.indices.size_bytes())
        {
            // The last word's upper half is unused; zero it so no stale bytes are read.
            indices[list.indices.size_bytes()] = 0;
            indices[list.indices.size_bytes() + 1] = 0;
        }

        vkx::RootDescriptors root{};
        root.srv(UiPassRegister::ui_vertices, cbuffer.range(vertices, vertex_size));
        root.srv(UiPassRegister::ui_indices, cbuffer.range(indices, index_size));

        for (const UiDrawCommand &command : list.commands)
        {
            VkRect2D scissor{};
            if (command.index_count == 0 || !scissor_of(command.clip_rect, origin, width, height, scissor))
            {
                continue;
            }
            if (command.index_offset > list.indices.size() ||
                command.index_count > list.indices.size() - command.index_offset)
            {
                continue;
            }

            u32 texture_index{u32_invalid_id};
            if (id::is_valid(command.surface_id))
            {
                if (command.surface_id == info.surface_id)
                {
                    continue;
                }
                texture_index = core::offscreen_surface_srv(SurfaceId{command.surface_id});
            }
            else
            {
                assert(id::is_valid(command.texture_id));
                const id::id_type texture_id{command.texture_id};
                content::texture::get_descriptor_indices(&texture_id, 1, &texture_index);
            }
            if (texture_index == u32_invalid_id)
            {
                continue;
            }

            hlsl::UiPassConstants *const constants{cbuffer.allocate<hlsl::UiPassConstants>()};
            assert(constants);
            if (!constants)
            {
                break;
            }
            *constants = {
                .Scale = scale,
                .Translate = translate,
                .TextureIndex = texture_index,
                .VertexOffset = command.vertex_offset,
                .IndexOffset = command.index_offset,
                .Padding = 0};

            root.cbv(UiPassRegister::ui_params, cbuffer.range(constants));
            root.push(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_root_sig);
            ::vkCmdSetScissor(cmd, 0, 1, &scissor);
            ::vkCmdDraw(cmd, command.index_count, 1, 0, 0);
        }
    }

    ::vkCmdEndRendering(cmd);
}

}
