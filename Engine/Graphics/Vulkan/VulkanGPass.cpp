// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanGPass.h"

#include "Components/Entity.h"
#include "Components/Transform.h"
#include "Content/ContentToEngine.h"
#include "Graphics/Camera.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "Utilities/MathSimd.h"
#include "VulkanContent.h"
#include "VulkanCore.h"
#include "VulkanLight.h"
#include "VulkanLightCulling.h"

#include <cstring>
#include <memory>

namespace primal::graphics::vulkan::gpass
{
namespace
{

#if _DEBUG
constexpr VkClearColorValue clear_value{{0.5f, 0.5f, 0.5f, 1.f}};
#else
constexpr VkClearColorValue clear_value{};
#endif

// The registers of the opaque material's root parameters (the counterpart of d3d12::gpass::OpaqueRootParameter, see
// TestShader.hlsl): b0 GlobalData, b1 PerObjectBuffer, t0 VertexPositions, t1 Elements, t2 MaterialData,
// t3 DirectionalLights, t4 CullableLights, t5 LightGrid, t6 LightIndexList.
struct OpaqueRegister
{
    enum : u32
    {
        global_shader_data = 0, // b0
        per_object_data = 1,    // b1
        position_buffer = 0,    // t0
        element_buffer = 1,     // t1
        material_data = 2,      // t2
        directional_lights = 3, // t3
        cullable_lights = 4,    // t4
        light_grid = 5,         // t5
        light_index_list = 6,   // t6
    };
};

// The frame's render item data of a surface: the items the surface's camera chose, their views, their materials and
// the ranges of their per-object and material data.
struct GpassCache
{
    // The render targets, sized to the surface and grown with it (never shrunk).
    VulkanRenderTexture main_buffer;
    VulkanDepthBuffer depth_buffer;
    math::u32v2 dimensions{.x = 0, .y = 0};

    utl::vector<id::id_type> render_item_ids;
    u32 descriptor_index_count{0};

    // NOTE: when adding new arrays, make sure to update resize().
    id::id_type *entity_ids{nullptr};
    id::id_type *submesh_gpu_ids{nullptr};
    id::id_type *material_ids{nullptr};
    VkPipeline *gpass_pipelines{nullptr};
    VkPipeline *depth_pipelines{nullptr};
    const vkx::RootSignature **root_signatures{nullptr};
    MaterialType::Type *material_types{nullptr};
    const u32 **descriptor_indices{nullptr};
    u32 *texture_counts{nullptr};
    const MaterialSurface **material_surfaces{nullptr};
    vkx::BufferRange *position_buffers{nullptr};
    vkx::BufferRange *element_buffers{nullptr};
    content::submesh::IndexBufferView *index_buffers{nullptr};
    VkPrimitiveTopology *primitive_topologies{nullptr};
    u32 *elements_types{nullptr};
    vkx::BufferRange *per_object_data{nullptr};
    vkx::BufferRange *material_data{nullptr};

    constexpr auto items_cache() const -> content::render_item::ItemsCache
    {
        return {
            .entity_ids = entity_ids,
            .submesh_gpu_ids = submesh_gpu_ids,
            .material_ids = material_ids,
            .gpass_pipelines = gpass_pipelines,
            .depth_pipelines = depth_pipelines,
            .elements_types = elements_types,
            .primitive_topologies = primitive_topologies};
    }

    constexpr auto views_cache() const -> content::submesh::ViewsCache
    {
        return {
            .position_buffers = position_buffers,
            .element_buffers = element_buffers,
            .index_buffers = index_buffers,
            .primitive_topologies = primitive_topologies,
            .elements_types = elements_types};
    }

    constexpr auto materials_cache() const -> content::material::MaterialsCache
    {
        return {
            .root_signatures = root_signatures,
            .material_types = material_types,
            .descriptor_indices = descriptor_indices,
            .texture_count = texture_counts,
            .material_surfaces = material_surfaces};
    }

    [[nodiscard]] constexpr auto size() const -> u32
    {
        return static_cast<u32>(render_item_ids.size());
    }

    auto clear() -> void
    {
        render_item_ids.clear();
        descriptor_index_count = 0;
    }

    auto resize() -> void
    {
        const u64 items_count{render_item_ids.size()};
        _entity_ids.resize(items_count);
        _submesh_gpu_ids.resize(items_count);
        _material_ids.resize(items_count);
        _gpass_pipelines.resize(items_count);
        _depth_pipelines.resize(items_count);
        _root_signatures.resize(items_count);
        _material_types.resize(items_count);
        _descriptor_indices.resize(items_count);
        _texture_counts.resize(items_count);
        _material_surfaces.resize(items_count);
        _position_buffers.resize(items_count);
        _element_buffers.resize(items_count);
        _index_buffers.resize(items_count);
        _primitive_topologies.resize(items_count);
        _elements_types.resize(items_count);
        _per_object_data.resize(items_count);
        _material_data.resize(items_count);

        entity_ids = _entity_ids.data();
        submesh_gpu_ids = _submesh_gpu_ids.data();
        material_ids = _material_ids.data();
        gpass_pipelines = _gpass_pipelines.data();
        depth_pipelines = _depth_pipelines.data();
        root_signatures = _root_signatures.data();
        material_types = _material_types.data();
        descriptor_indices = _descriptor_indices.data();
        texture_counts = _texture_counts.data();
        material_surfaces = _material_surfaces.data();
        position_buffers = _position_buffers.data();
        element_buffers = _element_buffers.data();
        index_buffers = _index_buffers.data();
        primitive_topologies = _primitive_topologies.data();
        elements_types = _elements_types.data();
        per_object_data = _per_object_data.data();
        material_data = _material_data.data();
    }

  private:
    utl::vector<id::id_type> _entity_ids;
    utl::vector<id::id_type> _submesh_gpu_ids;
    utl::vector<id::id_type> _material_ids;
    utl::vector<VkPipeline> _gpass_pipelines;
    utl::vector<VkPipeline> _depth_pipelines;
    utl::vector<const vkx::RootSignature *> _root_signatures;
    utl::vector<MaterialType::Type> _material_types;
    utl::vector<const u32 *> _descriptor_indices;
    utl::vector<u32> _texture_counts;
    utl::vector<const MaterialSurface *> _material_surfaces;
    utl::vector<vkx::BufferRange> _position_buffers;
    utl::vector<vkx::BufferRange> _element_buffers;
    utl::vector<content::submesh::IndexBufferView> _index_buffers;
    utl::vector<VkPrimitiveTopology> _primitive_topologies;
    utl::vector<u32> _elements_types;
    utl::vector<vkx::BufferRange> _per_object_data;
    utl::vector<vkx::BufferRange> _material_data;
};

// One cache per surface, indexed by the surface id; unique_ptr: the references stay valid while the rendering thread
// grows the vector for a new surface.
utl::vector<std::unique_ptr<GpassCache>> surface_caches;

// The buffer the position-only meshes' element buffer is bound to: a descriptor can't be empty.
VulkanBuffer zero_buffer_storage{};
vkx::BufferRange zero_buffer_range{};

auto surface_cache(const SurfaceId surface_id) -> GpassCache &
{
    const u32 index{id::index(surface_id)};
    if (index >= surface_caches.size())
    {
        surface_caches.resize(index + 1);
    }
    std::unique_ptr<GpassCache> &cache{surface_caches[index]};
    if (!cache)
    {
        cache = std::make_unique<GpassCache>();
    }
    return *cache;
}

// The frame's surface, which add_surface() made.
auto surface_cache(const VulkanFrameInfo &vulkan_info) -> GpassCache &
{
    const u32 index{id::index(SurfaceId{vulkan_info.surface_id})};
    assert(index < surface_caches.size() && surface_caches[index]);
    return *surface_caches[index];
}

auto create_buffers(GpassCache &cache, const math::u32v2 size) -> bool
{
    assert(size.x && size.y);
    cache.main_buffer.release();
    cache.depth_buffer.release();

    VkImageCreateInfo image_info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.extent = {.width = size.x, .height = size.y, .depth = 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.format = main_buffer_format;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    {
        VulkanTextureInitInfo info{};
        info.image_info = &image_info;
        cache.main_buffer = VulkanRenderTexture{info};
    }

    image_info.format = depth_buffer_format;
    image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    {
        VulkanTextureInitInfo info{};
        info.image_info = &image_info;
        cache.depth_buffer = VulkanDepthBuffer{info};
    }

    return cache.main_buffer.image() != VK_NULL_HANDLE && cache.depth_buffer.image() != VK_NULL_HANDLE;
}

auto create_zero_buffer() -> bool
{
    constexpr u32 size{256};
    VulkanBufferInitInfo info{};
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    info.size = size;
    info.alignment = 256;
    zero_buffer_storage = VulkanBuffer{info, true};
    if (!zero_buffer_storage.buffer())
    {
        return false;
    }
    std::memset(zero_buffer_storage.cpu_address(), 0, size);
    zero_buffer_range = {.buffer = zero_buffer_storage.buffer(), .offset = 0, .size = size};
    return true;
}

// Root CBVs/SRVs that change per render item (D3D12: set_root_parameters()).
auto add_per_item_root_parameters(vkx::RootDescriptors &root, const GpassCache &cache, const u32 cache_index) -> void
{
    assert(cache_index < cache.size());

    switch (cache.material_types[cache_index])
    {
        case MaterialType::opaque:
        {
            using reg = OpaqueRegister;
            const vkx::BufferRange &elements{cache.element_buffers[cache_index]};
            root.srv(reg::position_buffer, cache.position_buffers[cache_index]);
            // Position-only meshes have no element buffer (their vertex shaders don't read t1).
            root.srv(reg::element_buffer, elements.is_valid() ? elements : zero_buffer_range);
            root.cbv(reg::per_object_data, cache.per_object_data[cache_index]);
            root.srv(reg::material_data, cache.material_data[cache_index]);
        }
        break;
        default: break;
    }
}

auto draw_item(VkCommandBuffer cmd, const GpassCache &cache, const u32 cache_index) -> void
{
    const content::submesh::IndexBufferView &ibv{cache.index_buffers[cache_index]};
    const u32 index_count{ibv.size_in_bytes >> (ibv.index_type == VK_INDEX_TYPE_UINT16 ? 1 : 2)};
    ::vkCmdBindIndexBuffer(cmd, ibv.buffer, ibv.offset, ibv.index_type);
    ::vkCmdDrawIndexed(cmd, index_count, 1, 0, 0, 0);
}

// The depth prepass's draws.
auto record_depth_items(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info, const GpassCache &cache) -> void
{
    VkPipelineLayout current_layout{VK_NULL_HANDLE};
    VkPipeline current_pipeline{VK_NULL_HANDLE};

    for (u32 i{0}; i < cache.size(); ++i)
    {
        vkx::RootDescriptors root{};
        const vkx::RootSignature &signature{*cache.root_signatures[i]};
        if (current_layout != signature.layout)
        {
            current_layout = signature.layout;
            root.cbv(OpaqueRegister::global_shader_data, vulkan_info.global_shader_data);
            vkx::bind_resource_heap(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, signature);
        }

        if (current_pipeline != cache.depth_pipelines[i])
        {
            current_pipeline = cache.depth_pipelines[i];
            ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, current_pipeline);
        }

        add_per_item_root_parameters(root, cache, i);
        root.push(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, signature);
        draw_item(cmd, cache, i);
    }
}

// The gpass's draws.
auto record_gpass_items(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info, const GpassCache &cache) -> void
{
    VkPipelineLayout current_layout{VK_NULL_HANDLE};
    VkPipeline current_pipeline{VK_NULL_HANDLE};

    for (u32 i{0}; i < cache.size(); ++i)
    {
        vkx::RootDescriptors root{};
        const vkx::RootSignature &signature{*cache.root_signatures[i]};
        if (current_layout != signature.layout)
        {
            using reg = OpaqueRegister;
            current_layout = signature.layout;
            root.cbv(reg::global_shader_data, vulkan_info.global_shader_data);
            root.srv(reg::directional_lights, light::non_cullable_light_buffer(vulkan_info));
            root.srv(reg::cullable_lights, light::cullable_light_buffer(vulkan_info));
            // The light grid and the index list the culling wrote. The zero buffer stands in until the culling has run
            // for the surface's frame.
            const vkx::BufferRange &light_grid{delight::light_grid_opaque(vulkan_info)};
            const vkx::BufferRange &light_index_list{delight::light_index_list_opaque(vulkan_info)};
            root.srv(reg::light_grid, light_grid.is_valid() ? light_grid : zero_buffer_range);
            root.srv(reg::light_index_list, light_index_list.is_valid() ? light_index_list : zero_buffer_range);
            vkx::bind_resource_heap(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, signature);
        }

        if (current_pipeline != cache.gpass_pipelines[i])
        {
            current_pipeline = cache.gpass_pipelines[i];
            ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, current_pipeline);
        }

        add_per_item_root_parameters(root, cache, i);
        root.push(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, signature);
        draw_item(cmd, cache, i);
    }
}

}

auto initialize() -> bool
{
    // The zero buffer: the position-only meshes' element buffer is bound to it.
    return create_zero_buffer();
}

auto shutdown() -> void
{
    for (std::unique_ptr<GpassCache> &cache : surface_caches)
    {
        if (cache)
        {
            cache->main_buffer.release();
            cache->depth_buffer.release();
        }
    }
    surface_caches.clear();
    zero_buffer_storage.release();
    zero_buffer_range = {};
}

auto add_surface(const SurfaceId surface_id) -> void
{
    [[maybe_unused]] const GpassCache &cache{surface_cache(surface_id)};
}

auto remove_surface(const SurfaceId surface_id) -> void
{
    const u32 index{id::index(surface_id)};
    if (index >= surface_caches.size() || !surface_caches[index])
    {
        return;
    }
    surface_caches[index]->main_buffer.release();
    surface_caches[index]->depth_buffer.release();
    surface_caches[index].reset();
}

auto main_buffer(const VulkanFrameInfo &vulkan_info) -> const VulkanRenderTexture &
{
    return surface_cache(vulkan_info).main_buffer;
}

auto depth_buffer(const VulkanFrameInfo &vulkan_info) -> const VulkanDepthBuffer &
{
    return surface_cache(vulkan_info).depth_buffer;
}

auto zero_buffer() -> const vkx::BufferRange &
{
    return zero_buffer_range;
}

auto set_size(const VulkanFrameInfo &vulkan_info) -> void
{
    GpassCache &cache{surface_cache(vulkan_info)};
    math::u32v2 &d{cache.dimensions};
    const math::u32v2 size{.x = vulkan_info.surface_width, .y = vulkan_info.surface_height};
    if (!cache.main_buffer.image() || size.x > d.x || size.y > d.y)
    {
        d = {.x = std::max(size.x, d.x), .y = std::max(size.y, d.y)};
        create_buffers(cache, d);
    }
}

auto prepare(const VulkanFrameInfo &vulkan_info) -> void
{
    assert(vulkan_info.info && vulkan_info.camera);

    GpassCache &cache{surface_cache(vulkan_info)};
    cache.clear();
    if (!vulkan_info.info->render_item_ids || !vulkan_info.info->render_item_count)
    {
        return;
    }

    using namespace content;
    render_item::get_render_item_ids(*vulkan_info.info, cache.render_item_ids);
    cache.resize();
    const u32 items_count{cache.size()};

    render_item::get_items(cache.render_item_ids.data(), items_count, cache.items_cache());
    submesh::get_views(cache.submesh_gpu_ids, items_count, cache.views_cache());
    material::get_materials(cache.material_ids, items_count, cache.materials_cache(), cache.descriptor_index_count);

    ConstantBuffer &cbuffer{core::cbuffer()};

    // The material data: the material surface and the texture descriptor indices of every item.
    const u32 material_size{
        static_cast<u32>(items_count * sizeof(MaterialSurface) + cache.descriptor_index_count * sizeof(u32))};
    u32 *const material_words{static_cast<u32 *>(static_cast<void *>(cbuffer.allocate(material_size)))};
    u32 material_offset{0};
    for (u32 i{0}; i < items_count; ++i)
    {
        const u32 texture_count{cache.texture_counts[i]};
        const u32 item_size{static_cast<u32>(sizeof(MaterialSurface) / sizeof(u32)) + texture_count};
        cache.material_data[i] = cbuffer.range(material_words + material_offset, item_size * sizeof(u32));

        std::memcpy(&material_words[material_offset], cache.material_surfaces[i], sizeof(MaterialSurface));
        material_offset += static_cast<u32>(sizeof(MaterialSurface) / sizeof(u32));
        if (texture_count)
        {
            std::memcpy(&material_words[material_offset], cache.descriptor_indices[i], texture_count * sizeof(u32));
            material_offset += texture_count;
        }
    }
    assert(material_offset * sizeof(u32) == material_size);

    // The per-object data: one per entity (the render items of an entity are next to each other).
    id::id_type current_entity_id{id::invalid_id};
    hlsl::PerObjectData *current_data{nullptr};
    for (u32 i{0}; i < items_count; ++i)
    {
        if (current_entity_id != cache.entity_ids[i])
        {
            current_entity_id = cache.entity_ids[i];
            hlsl::PerObjectData data{};
            math::m4x4 world_matrix{};
            math::m4x4 inverse_world_matrix{};
            transform::get_transform_matrices(
                game_entity::EntityId{current_entity_id}, world_matrix, inverse_world_matrix);
            math::store(data.World, math::load(world_matrix));
            math::store(data.InvWorld, math::load(inverse_world_matrix));
            const math::mat world{math::load(data.World)};
            math::store(data.WorldViewProjection, math::mul(world, vulkan_info.camera->view_projection()));

            current_data = cbuffer.allocate<hlsl::PerObjectData>();
            std::memcpy(current_data, &data, sizeof(hlsl::PerObjectData));
        }

        assert(current_data);
        cache.per_object_data[i] = cbuffer.range(current_data);
    }
}

auto depth_prepass(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info) -> void
{
    const GpassCache &cache{surface_cache(vulkan_info)};

    // The depth prepass: the depth attachment only (the gpass's color target is not written).
    VkRenderingAttachmentInfo depth_attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth_attachment.imageView = cache.depth_buffer.dsv();
    depth_attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    // Reversed depth, the same as ClearDepthStencilView(0.f).
    depth_attachment.clearValue.depthStencil = {.depth = 0.f, .stencil = 0};

    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {
        .offset = {.x = 0, .y = 0},
        .extent = {.width = vulkan_info.surface_width, .height = vulkan_info.surface_height}};
    rendering.layerCount = 1;
    rendering.pDepthAttachment = &depth_attachment;

    ::vkCmdBeginRendering(cmd, &rendering);
    record_depth_items(cmd, vulkan_info, cache);
    ::vkCmdEndRendering(cmd);
}

auto render(VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info) -> void
{
    const GpassCache &cache{surface_cache(vulkan_info)};

    VkRenderingAttachmentInfo color_attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color_attachment.imageView = cache.main_buffer.rtv(0);
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attachment.clearValue.color = clear_value;

    // The depth test against the prepass, no writes (the gpass pipelines use depth_state.reversed_readonly).
    VkRenderingAttachmentInfo depth_attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth_attachment.imageView = cache.depth_buffer.dsv();
    depth_attachment.imageLayout = vkx::resource_states.depth_read.layout;
    depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_NONE;

    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {
        .offset = {.x = 0, .y = 0},
        .extent = {.width = vulkan_info.surface_width, .height = vulkan_info.surface_height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color_attachment;
    rendering.pDepthAttachment = &depth_attachment;

    ::vkCmdBeginRendering(cmd, &rendering);
    record_gpass_items(cmd, vulkan_info, cache);
    ::vkCmdEndRendering(cmd);
}

auto add_transitions_for_depth_prepass(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void
{
    const GpassCache &cache{surface_cache(vulkan_info)};
    // Both buffers are completely overwritten every frame (cleared), so each frame starts from
    // VK_IMAGE_LAYOUT_UNDEFINED, which also covers the first frame after they're (re)created. The barrier still has
    // to wait for the previous frame's readers (the post-process): a write after a read only needs an execution
    // dependency, hence no access mask.
    constexpr vkx::ResourceState depth_buffer_discard{
        .stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .access = VK_ACCESS_2_NONE,
        .layout = VK_IMAGE_LAYOUT_UNDEFINED};
    barriers.add(
        cache.depth_buffer.image(), VK_IMAGE_ASPECT_DEPTH_BIT, depth_buffer_discard, vkx::resource_states.depth_write);
}

auto add_transitions_for_gpass(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void
{
    const GpassCache &cache{surface_cache(vulkan_info)};
    constexpr vkx::ResourceState main_buffer_discard{
        .stage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .access = VK_ACCESS_2_NONE,
        .layout = VK_IMAGE_LAYOUT_UNDEFINED};
    barriers.add(
        cache.main_buffer.image(), VK_IMAGE_ASPECT_COLOR_BIT, main_buffer_discard, vkx::resource_states.render_target);
    barriers.add(
        cache.depth_buffer.image(),
        VK_IMAGE_ASPECT_DEPTH_BIT,
        vkx::resource_states.depth_write,
        vkx::resource_states.depth_read);
}

auto add_transitions_for_post_process(vkx::VulkanBarrier &barriers, const VulkanFrameInfo &vulkan_info) -> void
{
    const GpassCache &cache{surface_cache(vulkan_info)};
    barriers.add(
        cache.main_buffer.image(),
        VK_IMAGE_ASPECT_COLOR_BIT,
        vkx::resource_states.render_target,
        vkx::resource_states.pixel_shader_resource);
    // The depth buffer stays in depth_read, which the post-processing can sample.
}

}
