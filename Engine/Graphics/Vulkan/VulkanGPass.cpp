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

#include <algorithm>
#include <cstring>
#include <memory>

namespace primal::graphics::vulkan::gpass
{
namespace
{

// The render items whose content one job gathers (collect_render_items()).
constexpr u32 collect_batch_size{1024};
// The render items one command buffer records. Up to this many, the items are recorded on the frame thread: a
// secondary command buffer costs more than it saves.
constexpr u32 batch_size{512};
// The objects and the materials one job fills. A job must be worth waking a worker for: an object's data takes
// about 50 ns, so a thousand of them are the smallest batch that beats the wake-up.
constexpr u32 objects_per_job{4096};
constexpr u32 materials_per_job{4096};
// A surface with fewer items than this is filled on the frame thread: a job costs more than the work it does.
constexpr u32 parallel_fill_threshold{16384};
// The constant buffer space one object's data takes (the per-object data is aligned like the buffer).
constexpr u32 per_object_stride{
    static_cast<u32>(math::align_size_up<ConstantBuffer::alignment>(sizeof(hlsl::PerObjectData)))};

// The constant buffer space of an item's material data: the surface and the texture descriptor indices. Each item binds
// its own part as a storage buffer, whose offset has to be aligned.
auto material_stride(const u32 texture_count) -> u32
{
    return static_cast<u32>(math::align_size_up(
        sizeof(MaterialSurface) + texture_count * sizeof(u32), core::storage_buffer_offset_alignment()));
}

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
    u32 material_size{0}; // the bytes of all items' material data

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

    // The job plan: the objects' data (the world matrices) and the materials' data (the material surface and the
    // texture descriptor indices) are filled by jobs.
    utl::vector<id::id_type> object_entity_ids; // one entry per object
    utl::vector<u32> item_objects;              // the item's object
    utl::vector<u32> material_offsets;          // the item's offset in the material data
    u8 *material_bytes{nullptr};                // the material data's base
    u8 *objects{nullptr};                       // the objects' data's base
    u32 object_jobs{0};
    u32 material_jobs{0};

    // The batches of the recording: the depth prepass's and the gpass's secondary command buffers.
    utl::vector<VkCommandBuffer> depth_secondaries;
    utl::vector<VkCommandBuffer> gpass_secondaries;
    u32 batch_count{0};

    constexpr auto items_cache(const u32 offset) const -> content::render_item::ItemsCache
    {
        return {
            .entity_ids = entity_ids + offset,
            .submesh_gpu_ids = submesh_gpu_ids + offset,
            .material_ids = material_ids + offset,
            .gpass_pipelines = gpass_pipelines + offset,
            .depth_pipelines = depth_pipelines + offset,
            .elements_types = elements_types + offset,
            .primitive_topologies = primitive_topologies + offset};
    }

    constexpr auto views_cache(const u32 offset) const -> content::submesh::ViewsCache
    {
        return {
            .position_buffers = position_buffers + offset,
            .element_buffers = element_buffers + offset,
            .index_buffers = index_buffers + offset,
            .primitive_topologies = primitive_topologies + offset,
            .elements_types = elements_types + offset};
    }

    constexpr auto materials_cache(const u32 offset) const -> content::material::MaterialsCache
    {
        return {
            .root_signatures = root_signatures + offset,
            .material_types = material_types + offset,
            .descriptor_indices = descriptor_indices + offset,
            .texture_count = texture_counts + offset,
            .material_surfaces = material_surfaces + offset};
    }

    [[nodiscard]] constexpr auto size() const -> u32
    {
        return static_cast<u32>(render_item_ids.size());
    }

    auto clear() -> void
    {
        render_item_ids.clear();
        material_size = 0;
        // The job plan: a surface with nothing to draw contributes no jobs, and its data is not written.
        object_jobs = 0;
        material_jobs = 0;
        batch_count = 0;
        object_entity_ids.clear();
        objects = nullptr;
        material_bytes = nullptr;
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

// The depth prepass's draws of the items [begin, end).
auto record_depth_items(
    VkCommandBuffer cmd,
    const VulkanFrameInfo &vulkan_info,
    const GpassCache &cache,
    const u32 begin,
    const u32 end) -> void
{
    VkPipelineLayout current_layout{VK_NULL_HANDLE};
    VkPipeline current_pipeline{VK_NULL_HANDLE};

    for (u32 i{begin}; i < end; ++i)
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

// The gpass's draws of the items [begin, end).
auto record_gpass_items(
    VkCommandBuffer cmd,
    const VulkanFrameInfo &vulkan_info,
    const GpassCache &cache,
    const u32 begin,
    const u32 end) -> void
{
    VkPipelineLayout current_layout{VK_NULL_HANDLE};
    VkPipeline current_pipeline{VK_NULL_HANDLE};

    for (u32 i{begin}; i < end; ++i)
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

// One rendering pass over the surface's items: into the primary command buffer, or, when the jobs recorded the
// pass's batches into secondary command buffers, by executing those in order.
using record_function = auto (*)(VkCommandBuffer, const VulkanFrameInfo &, const GpassCache &, u32, u32) -> void;

auto record_pass(
    VkCommandBuffer cmd,
    VkRenderingInfo rendering,
    const VulkanFrameInfo &vulkan_info,
    const GpassCache &cache,
    const utl::vector<VkCommandBuffer> &secondaries,
    record_function record) -> void
{
    if (!cache.batch_count)
    {
        ::vkCmdBeginRendering(cmd, &rendering);
        record(cmd, vulkan_info, cache, 0, cache.size());
        ::vkCmdEndRendering(cmd);
        return;
    }

    for (const VkCommandBuffer secondary : secondaries)
    {
        if (secondary == VK_NULL_HANDLE)
        {
            // A batch that failed to be recorded: the pass is skipped, not executed with a stale handle.
            log::error(log::Category::vulkan, "A recording batch failed: the pass is skipped.");
            return;
        }
    }

    rendering.flags |= VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT;
    ::vkCmdBeginRendering(cmd, &rendering);
    ::vkCmdExecuteCommands(cmd, cache.batch_count, secondaries.data());
    ::vkCmdEndRendering(cmd);
}

// What a secondary command buffer recorded for a render pass instance of vkCmdBeginRendering() states: its formats.
struct PassInheritance
{
    VkFormat color_format{VK_FORMAT_UNDEFINED};
    VkCommandBufferInheritanceRenderingInfo rendering{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO};
    VkCommandBufferInheritanceInfo info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};

    explicit PassInheritance(const VkFormat format)
        : color_format{format}
    {
        rendering.colorAttachmentCount = color_format == VK_FORMAT_UNDEFINED ? 0 : 1;
        rendering.pColorAttachmentFormats = &color_format;
        rendering.depthAttachmentFormat = depth_buffer_format;
        rendering.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        info.pNext = &rendering;
    }
    DISABLE_COPY_AND_MOVE(PassInheritance);
    ~PassInheritance() = default;
};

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

auto collect_render_items(const FrameInfo &info, const SurfaceId surface_id) -> u64
{
    GpassCache &cache{surface_cache(surface_id)};
    cache.clear();
    // No camera (e.g. the SURFACES test) or nothing to draw.
    if (!id::is_valid(info.camera_entity) || !info.render_item_ids || !info.render_item_count)
    {
        return 0;
    }

    using namespace content;
    // The LOD expansion: the scene's items become the backend's items (a geometry can have several).
    render_item::get_render_item_ids(info, cache.render_item_ids);
    cache.resize();
    const u32 items_count{cache.size()};

    // The content is read under shared locks, so the surfaces read it at the same time. The items of a surface are
    // gathered in batches: the lock is taken per batch, not for the whole surface.
    //
    // The batches are not jobs: a batch's gather is a few microseconds, and waking a worker costs more.
    // The surfaces are the jobs.
    for (u32 begin{0}; begin < items_count; begin += collect_batch_size)
    {
        const u32 end{std::min(begin + collect_batch_size, items_count)};
        const u32 count{end - begin};
        const render_item::ItemsCache items_cache{cache.items_cache(begin)};
        render_item::get_items(&cache.render_item_ids[begin], count, items_cache);
        submesh::get_views(items_cache.submesh_gpu_ids, count, cache.views_cache(begin));
        u32 batch_index_count{0};
        material::get_materials(items_cache.material_ids, count, cache.materials_cache(begin), batch_index_count);
    }
    cache.material_size = 0;
    for (u32 i{0}; i < items_count; ++i)
    {
        cache.material_size += material_stride(cache.texture_counts[i]);
    }

    // The constant buffer bytes the surface's items need: the material data and the per-object data. At most: every
    // item is its own object (the items of an entity share theirs).
    return math::align_size_up<ConstantBuffer::alignment>(static_cast<u64>(cache.material_size)) +
           static_cast<u64>(items_count) * per_object_stride;
}

// The objects' data of the objects [begin, end): the world matrices.
auto fill_objects(const VulkanFrameInfo &vulkan_info, const GpassCache &cache, const u32 begin, const u32 end) -> void
{
    const math::mat view_projection{vulkan_info.camera->view_projection()};
    for (u32 i{begin}; i < end; ++i)
    {
        hlsl::PerObjectData data{};
        math::m4x4 world_matrix{};
        math::m4x4 inverse_world_matrix{};
        transform::get_transform_matrices(
            game_entity::EntityId{cache.object_entity_ids[i]}, world_matrix, inverse_world_matrix);
        math::store(data.World, math::load(world_matrix));
        math::store(data.InvWorld, math::load(inverse_world_matrix));
        const math::mat world{math::load(data.World)};
        math::store(data.WorldViewProjection, math::mul(world, view_projection));
        data.EntityId = cache.object_entity_ids[i];

        std::memcpy(cache.objects + static_cast<size_t>(i) * per_object_stride, &data, sizeof(hlsl::PerObjectData));
    }
}

// The materials' data of the items [begin, end): the material surface and the texture descriptor indices.
auto fill_materials(const GpassCache &cache, const u32 begin, const u32 end) -> void
{
    for (u32 i{begin}; i < end; ++i)
    {
        u8 *const item_data{cache.material_bytes + cache.material_offsets[i] * sizeof(u32)};
        std::memcpy(item_data, cache.material_surfaces[i], sizeof(MaterialSurface));
        const u32 texture_count{cache.texture_counts[i]};
        if (texture_count)
        {
            std::memcpy(item_data + sizeof(MaterialSurface), cache.descriptor_indices[i], texture_count * sizeof(u32));
        }
    }
}

auto prepare_render_frame(const VulkanFrameInfo &vulkan_info) -> void
{
    GpassCache &cache{surface_cache(vulkan_info)};
    const u32 items_count{cache.size()};
    // No camera (e.g. the SURFACES test) or nothing to draw: collect_render_items() left the cache empty.
    if (!items_count || !vulkan_info.camera)
    {
        return;
    }

    ConstantBuffer &cbuffer{core::cbuffer()};

    // The material data: the material surface and the texture descriptor indices of every item. The addresses are
    // made here; the jobs write the data.
    u32 *const material_words{static_cast<u32 *>(static_cast<void *>(cbuffer.allocate(cache.material_size)))};
    cache.material_bytes = reinterpret_cast<u8 *>(material_words);
    cache.material_offsets.resize(items_count);
    u32 material_offset{0};
    for (u32 i{0}; i < items_count; ++i)
    {
        const u32 texture_count{cache.texture_counts[i]};
        const u32 item_size{static_cast<u32>(sizeof(MaterialSurface) / sizeof(u32)) + texture_count};
        cache.material_offsets[i] = material_offset;
        cache.material_data[i] = cbuffer.range(material_words + material_offset, item_size * sizeof(u32));

        material_offset += material_stride(texture_count) / static_cast<u32>(sizeof(u32));
    }
    assert(material_offset * sizeof(u32) == cache.material_size);

    // The per-object data: one per entity (the render items of an entity are next to each other).
    cache.object_entity_ids.clear();
    cache.item_objects.resize(items_count);
    for (u32 i{0}; i < items_count; ++i)
    {
        if (cache.object_entity_ids.empty() || cache.object_entity_ids.back() != cache.entity_ids[i])
        {
            cache.object_entity_ids.push_back(cache.entity_ids[i]);
        }
        cache.item_objects[i] = static_cast<u32>(cache.object_entity_ids.size() - 1);
    }
    const u32 object_count{static_cast<u32>(cache.object_entity_ids.size())};
    cache.objects = cbuffer.allocate(object_count * per_object_stride);
    assert(cache.objects);
    for (u32 i{0}; i < items_count; ++i)
    {
        u8 *const object{cache.objects + static_cast<size_t>(cache.item_objects[i]) * per_object_stride};
        cache.per_object_data[i] = cbuffer.range(object, sizeof(hlsl::PerObjectData));
    }

    // The job plan: the objects' data and the materials' data. A small surface is filled on the frame thread: a job
    // costs more than the work it does.
    cache.object_jobs = 0;
    cache.material_jobs = 0;
    if (items_count > parallel_fill_threshold)
    {
        cache.object_jobs = (object_count + objects_per_job - 1) / objects_per_job;
        cache.material_jobs = (items_count + materials_per_job - 1) / materials_per_job;
    }
    else
    {
        // The data is written here, on the frame thread.
        fill_objects(vulkan_info, cache, 0, object_count);
        fill_materials(cache, 0, items_count);
    }
}

auto run_job(const VulkanFrameInfo &vulkan_info, u32 job) -> void
{
    GpassCache &cache{surface_cache(vulkan_info)};
    if (job < cache.object_jobs)
    {
        const u32 begin{job * objects_per_job};
        const u32 object_count{static_cast<u32>(cache.object_entity_ids.size())};
        fill_objects(vulkan_info, cache, begin, std::min(begin + objects_per_job, object_count));
        return;
    }
    job -= cache.object_jobs;
    if (job < cache.material_jobs)
    {
        const u32 begin{job * materials_per_job};
        fill_materials(cache, begin, std::min(begin + materials_per_job, cache.size()));
        return;
    }
    job -= cache.material_jobs;

    // The recording's batches: the depth prepass's and the gpass's. Each batch is a secondary command buffer of the
    // calling thread's pool.
    const u32 batch_count{cache.batch_count};
    assert(job < 2 * batch_count);
    const bool is_gpass{job >= batch_count};
    const u32 batch{is_gpass ? job - batch_count : job};
    const PassInheritance inheritance{is_gpass ? main_buffer_format : VK_FORMAT_UNDEFINED};

    // The viewport and the scissor are dynamic state, which a secondary command buffer doesn't inherit.
    const VkCommandBuffer secondary{core::begin_secondary(inheritance.info)};
    vkx::set_viewport(secondary, vulkan_info.surface_width, vulkan_info.surface_height);
    const u32 begin{batch * batch_size};
    const u32 end{std::min(begin + batch_size, cache.size())};
    {
        // The marker goes into the secondary: a batch is its own command buffer.
        const vkx::ScopedMarker marker{secondary, is_gpass ? "GPass batch" : "Depth prepass batch"};
        if (is_gpass)
        {
            record_gpass_items(secondary, vulkan_info, cache, begin, end);
        }
        else
        {
            record_depth_items(secondary, vulkan_info, cache, begin, end);
        }
    }
    VK_CALL(::vkEndCommandBuffer(secondary));
    (is_gpass ? cache.gpass_secondaries : cache.depth_secondaries)[batch] = secondary;
}

auto item_count(const VulkanFrameInfo &vulkan_info) -> u32
{
    return surface_cache(vulkan_info).size();
}

auto draw_items(const VulkanFrameInfo &vulkan_info) -> DrawItems
{
    const GpassCache &cache{surface_cache(vulkan_info)};
    const u32 count{cache.size()};
    return {
        .entity_ids = {cache.entity_ids, count},
        .position_buffers = {cache.position_buffers, count},
        .index_buffers = {cache.index_buffers, count},
        .primitive_topologies = {cache.primitive_topologies, count},
        .per_object_data = {cache.per_object_data, count}};
}

auto plan_jobs(const VulkanFrameInfo &vulkan_info) -> u32
{
    GpassCache &cache{surface_cache(vulkan_info)};
    const u32 items_count{cache.size()};
    const u32 fill_jobs{cache.object_jobs + cache.material_jobs};
    cache.batch_count = 0;
    // Up to batch_size items, the draws are recorded on the frame thread: a secondary command buffer costs more
    // than it saves.
    if (!core::parallel_recording_enabled() || items_count <= batch_size)
    {
        return fill_jobs;
    }

    const u32 batch_count{(items_count + batch_size - 1) / batch_size};
    // The handles are cleared: a batch that is not recorded this frame must not be executed with the frame before's.
    cache.depth_secondaries.clear();
    cache.depth_secondaries.resize(batch_count, VK_NULL_HANDLE);
    cache.gpass_secondaries.clear();
    cache.gpass_secondaries.resize(batch_count, VK_NULL_HANDLE);
    cache.batch_count = batch_count;
    return fill_jobs + 2 * batch_count;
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

    record_pass(cmd, rendering, vulkan_info, cache, cache.depth_secondaries, &record_depth_items);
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

    record_pass(cmd, rendering, vulkan_info, cache, cache.gpass_secondaries, &record_gpass_items);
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
