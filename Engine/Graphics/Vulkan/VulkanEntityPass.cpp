// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanEntityPass.h"

#include "Graphics/Picking.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "VulkanCore.h"
#include "VulkanGPass.h"
#include "VulkanHelpers.h"
#include "VulkanMemoryAllocator.h"
#include "VulkanResources.h"
#include "VulkanShaders.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <memory>
#include <utility>

namespace primal::graphics::vulkan::entity_pass
{
namespace
{

constexpr VkFormat id_format{VK_FORMAT_R32_UINT};
constexpr size_t topology_count{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP + 1};

// The registers of EntityId.hlsl (b0, t0) and of Outline.hlsl (b0).
struct EntityPassRegister
{
    enum : u32
    {
        per_object_data = 0,   // b0
        position_buffer = 0,   // t0
        outline_constants = 0, // b0
    };
};

struct Pick
{
    id::id_type surface_id{id::invalid_id};
    u32 x{0};
    u32 y{0};
    pick_callback callback;
    VkBuffer buffer{VK_NULL_HANDLE};
    u32 frame_index{u32_invalid_id}; // the frame that draws it; u32_invalid_id until one does
    u32 failures{0};                 // the buffer could not be created
};

// The outlined shape of a surface. Grown with it, never shrunk.
struct OutlineShape
{
    VulkanRenderTexture ids;
    math::u32v2 size{};
};

// One pipeline per render target format, as for the post-process.
struct FormatPipeline
{
    VkFormat format{VK_FORMAT_UNDEFINED};
    VkPipeline pipeline{VK_NULL_HANDLE};
};

using topology_pipelines = std::array<VkPipeline, topology_count>;

vkx::RootSignature id_root_sig{};
vkx::RootSignature outline_root_sig{};
topology_pipelines pick_pipelines{};  // with a depth test: the nearest mesh wins
topology_pipelines shape_pipelines{}; // without: the whole shape, wherever it stands
utl::vector<FormatPipeline> outline_pipelines;

// One pixel, which every pick is drawn into.
VulkanRenderTexture pick_ids;
VulkanDepthBuffer pick_depth;

utl::vector<Pick> picks;
utl::vector<Pick> finished_picks;
utl::vector<std::unique_ptr<OutlineShape>> shapes; // by the surface id's index
utl::vector<u32> outlined_items;                   // kept between frames (no allocation)

auto image_info(const VkFormat format, const VkImageUsageFlags usage, const math::u32v2 size) -> VkImageCreateInfo
{
    VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent = {.width = size.x, .height = size.y, .depth = 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.format = format;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return info;
}

auto create_pick_targets() -> bool
{
    const VkImageCreateInfo ids{
        image_info(id_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, {.x = 1, .y = 1})};
    pick_ids = VulkanRenderTexture{VulkanTextureInitInfo{.image_info = &ids}};
    const VkImageCreateInfo depth{
        image_info(gpass::depth_buffer_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, {.x = 1, .y = 1})};
    pick_depth = VulkanDepthBuffer{VulkanTextureInitInfo{.image_info = &depth}};
    return pick_ids.image() != VK_NULL_HANDLE && pick_depth.image() != VK_NULL_HANDLE;
}

auto create_root_signatures() -> bool
{
    using parameter = vkx::RootParameter;
    using reg = EntityPassRegister;
    const parameter id_parameters[]{
        parameter::cbv(reg::per_object_data, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
        parameter::srv(reg::position_buffer, VK_SHADER_STAGE_VERTEX_BIT),
    };
    id_root_sig = vkx::create_root_signature(
        &id_parameters[0], static_cast<u32>(std::size(id_parameters)), "Entity id root signature");
    const parameter outline_parameters[]{parameter::cbv(reg::outline_constants, VK_SHADER_STAGE_FRAGMENT_BIT)};
    outline_root_sig = vkx::create_root_signature(
        &outline_parameters[0], static_cast<u32>(std::size(outline_parameters)), "Outline root signature");
    return id_root_sig.is_valid() && outline_root_sig.is_valid();
}

auto create_id_pipeline(const VkPrimitiveTopology topology, const bool is_pick) -> VkPipeline
{
    vkx::GraphicsPipelineDesc desc{};
    desc.layout = id_root_sig.layout;
    desc.vs = shaders::get_engine_shader(shaders::EngineShader::entity_id_vs);
    desc.ps = shaders::get_engine_shader(shaders::EngineShader::entity_id_ps);
    desc.topology = topology;
    desc.rasterizer = vkx::rasterizer_state.backface_cull; // as the gpass draws them
    desc.render_target_formats[0] = id_format;
    desc.render_target_count = 1;
    if (is_pick)
    {
        desc.depth_stencil = vkx::depth_state.reversed;
        desc.depth_format = gpass::depth_buffer_format;
    }
    return vkx::create_graphics_pipeline(desc, is_pick ? "Pick pipeline" : "Outline shape pipeline");
}

auto create_outline_pipeline(const VkFormat format) -> VkPipeline
{
    vkx::GraphicsPipelineDesc desc{};
    desc.layout = outline_root_sig.layout;
    desc.vs = shaders::get_engine_shader(shaders::EngineShader::fullscreen_triangle_vs);
    desc.ps = shaders::get_engine_shader(shaders::EngineShader::outline_ps);
    desc.rasterizer = vkx::rasterizer_state.no_cull;
    desc.blend = vkx::blend_state.alpha_blend;
    // Where the picture is empty its alpha can be 0, and the UI blends by it: the line is opaque there too.
    desc.blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    desc.blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    desc.render_target_formats[0] = format;
    desc.render_target_count = 1;
    return vkx::create_graphics_pipeline(desc, "Outline pipeline");
}

auto get_id_pipeline(const VkPrimitiveTopology topology, const bool is_pick) -> VkPipeline
{
    assert(static_cast<size_t>(topology) < topology_count);
    VkPipeline &pipeline{(is_pick ? pick_pipelines : shape_pipelines).at(static_cast<size_t>(topology))};
    if (pipeline == VK_NULL_HANDLE)
    {
        pipeline = create_id_pipeline(topology, is_pick);
    }
    return pipeline;
}

auto get_outline_pipeline(const VkFormat format) -> VkPipeline
{
    for (const FormatPipeline &entry : outline_pipelines)
    {
        if (entry.format == format)
        {
            return entry.pipeline;
        }
    }
    const VkPipeline pipeline{create_outline_pipeline(format)};
    if (pipeline != VK_NULL_HANDLE)
    {
        outline_pipelines.emplace_back(FormatPipeline{.format = format, .pipeline = pipeline});
    }
    return pipeline;
}

// They are made again when they are needed.
auto release_pipelines() -> void
{
    for (topology_pipelines *const pipelines : {&pick_pipelines, &shape_pipelines})
    {
        for (VkPipeline &pipeline : *pipelines)
        {
            if (pipeline != VK_NULL_HANDLE)
            {
                core::deferred_release(pipeline);
                pipeline = VK_NULL_HANDLE;
            }
        }
    }
    for (const FormatPipeline &entry : outline_pipelines)
    {
        core::deferred_release(entry.pipeline);
    }
    outline_pipelines.clear();
}

auto destroy_buffer(Pick &pick) -> void
{
    if (pick.buffer != VK_NULL_HANDLE)
    {
        memory::destroy_buffer(pick.buffer);
        pick.buffer = VK_NULL_HANDLE;
    }
}

// False: the next frame that renders the surface tries again.
auto create_buffer(Pick &pick) -> bool
{
    const memory::BufferCreateInfo info{
        .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .size = sizeof(u32),
        .alignment = 16,
        .host_visible = true,
        .persistently_mapped = true,
        .host_readable = true,
    };
    if (memory::create_buffer(info, pick.buffer))
    {
        vkx::set_name(pick.buffer, "Pick Buffer");
        return true;
    }
    pick.buffer = VK_NULL_HANDLE;
    ++pick.failures;
    if (pick.failures > 1)
    {
        log::error(
            log::Category::vulkan,
            "The pick buffer of surface {} could not be created ({} attempts in a row).",
            pick.surface_id,
            pick.failures);
    }
    return false;
}

// Draws one item. `current` is the pipeline that is bound.
auto draw_item(
    const VkCommandBuffer cmd,
    const gpass::DrawItems &items,
    const u32 index,
    const bool is_pick,
    VkPipeline &current) -> void
{
    const VkPipeline pipeline{get_id_pipeline(items.primitive_topologies[index], is_pick)};
    if (pipeline == VK_NULL_HANDLE)
    {
        return;
    }
    if (pipeline != current)
    {
        ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        current = pipeline;
    }
    vkx::RootDescriptors root{};
    root.cbv(EntityPassRegister::per_object_data, items.per_object_data[index]);
    root.srv(EntityPassRegister::position_buffer, items.position_buffers[index]);
    root.push(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, id_root_sig);
    const content::submesh::IndexBufferView &ibv{items.index_buffers[index]};
    const u32 index_count{ibv.size_in_bytes >> (ibv.index_type == VK_INDEX_TYPE_UINT16 ? 1 : 2)};
    ::vkCmdBindIndexBuffer(cmd, ibv.buffer, ibv.offset, ibv.index_type);
    ::vkCmdDrawIndexed(cmd, index_count, 1, 0, 0, 0);
}

auto id_attachment(const VkImageView view) -> VkRenderingAttachmentInfo
{
    VkRenderingAttachmentInfo attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    attachment.imageView = view;
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // to 0: no mesh
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    return attachment;
}

auto rendering_info(const VkRenderingAttachmentInfo &color, const u32 width, const u32 height) -> VkRenderingInfo
{
    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {.offset = {.x = 0, .y = 0}, .extent = {.width = width, .height = height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    return rendering;
}

// The surface's picture, moved so that the pick's pixel is the one of the target.
auto record_pick(
    const VkCommandBuffer cmd,
    const VulkanFrameInfo &info,
    const gpass::DrawItems &items,
    const Pick &pick) -> void
{
    // The pick before this one: its copy, and its depth. The contents aren't needed.
    constexpr vkx::ResourceState copied{
        .stage = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, .access = VK_ACCESS_2_NONE, .layout = VK_IMAGE_LAYOUT_UNDEFINED};
    vkx::ResourceState old_depth{vkx::resource_states.depth_write};
    old_depth.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    vkx::VulkanBarrier barriers{};
    barriers.add(pick_ids.image(), VK_IMAGE_ASPECT_COLOR_BIT, copied, vkx::resource_states.render_target);
    barriers.add(pick_depth.image(), VK_IMAGE_ASPECT_DEPTH_BIT, old_depth, vkx::resource_states.depth_write);
    barriers.apply(cmd);

    const VkRenderingAttachmentInfo color{id_attachment(pick_ids.rtv(0))};
    VkRenderingAttachmentInfo depth{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = pick_depth.dsv();
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // to 0: the farthest, as depth is reversed
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkRenderingInfo rendering{rendering_info(color, 1, 1)};
    rendering.pDepthAttachment = &depth;

    const vkx::ScopedMarker marker{cmd, "Pick"};
    ::vkCmdBeginRendering(cmd, &rendering);
    // Upside down, like vkx::set_viewport().
    const f32 height{static_cast<f32>(info.surface_height)};
    const VkViewport viewport{
        .x = -static_cast<f32>(pick.x),
        .y = height - static_cast<f32>(pick.y),
        .width = static_cast<f32>(info.surface_width),
        .height = -height,
        .minDepth = 0.f,
        .maxDepth = 1.f};
    constexpr VkRect2D scissor{.offset = {.x = 0, .y = 0}, .extent = {.width = 1, .height = 1}};
    ::vkCmdSetViewport(cmd, 0, 1, &viewport);
    ::vkCmdSetScissor(cmd, 0, 1, &scissor);
    // A pixel outside of the surface has nothing.
    if (pick.x < info.surface_width && pick.y < info.surface_height)
    {
        VkPipeline current{VK_NULL_HANDLE};
        for (u32 i{0}; i < items.entity_ids.size(); ++i)
        {
            draw_item(cmd, items, i, true, current);
        }
    }
    ::vkCmdEndRendering(cmd);

    vkx::transition_image(
        cmd,
        pick_ids.image(),
        VK_IMAGE_ASPECT_COLOR_BIT,
        vkx::resource_states.render_target,
        vkx::resource_states.copy_source);
    VkBufferImageCopy region{};
    region.imageSubresource = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1};
    region.imageExtent = {.width = 1, .height = 1, .depth = 1};
    ::vkCmdCopyImageToBuffer(cmd, pick_ids.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pick.buffer, 1, &region);
}

}

auto initialize() -> bool
{
    return create_root_signatures() && create_pick_targets();
}

auto shutdown() -> void
{
    // Picks still waiting are dropped without their callbacks.
    for (utl::vector<Pick> *const list : {&picks, &finished_picks})
    {
        for (Pick &pick : *list)
        {
            destroy_buffer(pick);
        }
        list->clear();
    }
    shapes.clear();
    pick_ids.release();
    pick_depth.release();
    release_pipelines();
    vkx::release(id_root_sig);
    vkx::release(outline_root_sig);
    id_root_sig = {};
    outline_root_sig = {};
}

auto reload() -> bool
{
    release_pipelines();
    return get_id_pipeline(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, true) != VK_NULL_HANDLE &&
           get_id_pipeline(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, false) != VK_NULL_HANDLE &&
           get_outline_pipeline(VK_FORMAT_R16G16B16A16_SFLOAT) != VK_NULL_HANDLE;
}

auto request_pick(const SurfaceId surface_id, const u32 x, const u32 y, pick_callback callback) -> void
{
    Pick pick{};
    pick.surface_id = surface_id;
    pick.x = x;
    pick.y = y;
    pick.callback = std::move(callback);
    picks.push_back(std::move(pick));
}

auto remove_surface(const SurfaceId surface_id) -> void
{
    for (u64 i{0}; i < picks.size();)
    {
        if (picks[i].surface_id == surface_id)
        {
            destroy_buffer(picks[i]);
            picks.erase(i);
        }
        else
        {
            ++i;
        }
    }
    if (const u32 index{id::index(surface_id)}; index < shapes.size())
    {
        shapes[index].reset();
    }
}

auto collect_finished_picks(const u32 frame_index) -> void
{
    assert(finished_picks.empty());
    for (u64 i{0}; i < picks.size();)
    {
        if (picks[i].frame_index == frame_index)
        {
            finished_picks.push_back(std::move(picks[i]));
            picks.erase(i);
        }
        else
        {
            ++i;
        }
    }
}

auto call_finished_picks() -> void
{
    for (u64 i{0}; i < finished_picks.size(); ++i)
    {
        Pick &pick{finished_picks[i]};
        memory::invalidate_buffer(pick.buffer);
        const auto *const value{static_cast<const u32 *>(memory::mapped_address(pick.buffer))};
        assert(value);
        // The shader adds 1, so that 0 is no mesh.
        const id::id_type entity{value != nullptr && *value != 0 ? id::id_type{*value - 1} : id::invalid_id};
        destroy_buffer(pick);
        pick.callback(entity);
    }
    finished_picks.clear();
}

auto prepare(const VulkanFrameInfo &info, const Outline &outline) -> void
{
    if (outline.entities.empty())
    {
        return;
    }
    const u32 index{id::index(SurfaceId{info.surface_id})};
    if (index >= shapes.size())
    {
        shapes.resize(index + 1);
    }
    if (!shapes[index])
    {
        shapes[index] = std::make_unique<OutlineShape>();
    }
    OutlineShape &shape{*shapes[index]};
    if (shape.ids.image() != VK_NULL_HANDLE && info.surface_width <= shape.size.x &&
        info.surface_height <= shape.size.y)
    {
        return;
    }
    shape.size = {.x = std::max(info.surface_width, shape.size.x), .y = std::max(info.surface_height, shape.size.y)};
    const VkImageCreateInfo ids{image_info(id_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, shape.size)};
    shape.ids = VulkanRenderTexture{VulkanTextureInitInfo{.image_info = &ids}};
}

auto record_picks(const VkCommandBuffer cmd, const VulkanFrameInfo &info) -> void
{
    bool is_any_drawn{false};
    for (Pick &pick : picks)
    {
        if (pick.surface_id != info.surface_id || pick.frame_index != u32_invalid_id || !create_buffer(pick))
        {
            continue;
        }
        record_pick(cmd, info, gpass::draw_items(info), pick);
        pick.frame_index = info.frame_index;
        is_any_drawn = true;
    }
    if (!is_any_drawn)
    {
        return;
    }
    // The host reads the buffers after the frame's fence.
    VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    ::vkCmdPipelineBarrier2(cmd, &dependency);
}

auto record_outline(
    const VkCommandBuffer cmd,
    const VulkanFrameInfo &info,
    const Outline &outline,
    const VkImageView target_view,
    const VkFormat target_format) -> void
{
    const gpass::DrawItems items{gpass::draw_items(info)};
    find_outlined_items(items.entity_ids, outline.entities, outlined_items);
    if (outlined_items.empty())
    {
        return;
    }
    const OutlineShape &shape{*shapes[id::index(SurfaceId{info.surface_id})]};
    const VkPipeline pipeline{get_outline_pipeline(target_format)};
    hlsl::OutlineConstants *const constants{core::cbuffer().allocate<hlsl::OutlineConstants>()};
    if (shape.ids.image() == VK_NULL_HANDLE || pipeline == VK_NULL_HANDLE || constants == nullptr)
    {
        return;
    }
    *constants = {
        .Color = outline.color,
        .SurfaceSize = {.x = info.surface_width, .y = info.surface_height},
        .IdTextureIndex = shape.ids.srv().index,
        .Padding = 0};

    const vkx::ScopedMarker marker{cmd, "Outline"};
    // The shape. The outline of the frame before may still read it, and its contents aren't needed.
    constexpr vkx::ResourceState discarded{
        .stage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .access = VK_ACCESS_2_NONE,
        .layout = VK_IMAGE_LAYOUT_UNDEFINED};
    vkx::transition_image(
        cmd, shape.ids.image(), VK_IMAGE_ASPECT_COLOR_BIT, discarded, vkx::resource_states.render_target);
    vkx::set_viewport(cmd, info.surface_width, info.surface_height);
    const VkRenderingAttachmentInfo ids{id_attachment(shape.ids.rtv(0))};
    const VkRenderingInfo shape_rendering{rendering_info(ids, info.surface_width, info.surface_height)};
    ::vkCmdBeginRendering(cmd, &shape_rendering);
    VkPipeline current{VK_NULL_HANDLE};
    for (const u32 item : outlined_items)
    {
        draw_item(cmd, items, item, false, current);
    }
    ::vkCmdEndRendering(cmd);
    vkx::transition_image(
        cmd,
        shape.ids.image(),
        VK_IMAGE_ASPECT_COLOR_BIT,
        vkx::resource_states.render_target,
        vkx::resource_states.pixel_shader_resource);

    // The line around it, over the picture.
    VkRenderingAttachmentInfo target{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    target.imageView = target_view;
    target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    target.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    const VkRenderingInfo rendering{rendering_info(target, info.surface_width, info.surface_height)};
    vkx::RootDescriptors root{};
    root.cbv(EntityPassRegister::outline_constants, core::cbuffer().range(constants));
    ::vkCmdBeginRendering(cmd, &rendering);
    ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkx::bind_resource_heap(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, outline_root_sig);
    root.push(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, outline_root_sig);
    ::vkCmdDraw(cmd, 3, 1, 0, 0);
    ::vkCmdEndRendering(cmd);
}

}
