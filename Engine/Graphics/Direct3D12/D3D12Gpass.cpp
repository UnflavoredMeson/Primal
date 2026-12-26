// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12GPass.h"

#include "Components/Entity.h"
#include "Components/Transform.h"
#include "D3D12Content.h"
#include "D3D12Core.h"
#include "D3D12Light.h"
#include "D3D12LightCulling.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "Utilities/MathSimd.h"

#include <algorithm>

namespace primal::graphics::d3d12::gpass
{
namespace
{

constexpr math::u32v2 initial_dimensions{.x = 100, .y = 100};

// The render items whose content one job gathers (collect_render_items()).
constexpr u32 collect_batch_size{1024};
// The render items one command list records. Up to this many, the items are recorded on the frame thread: a command
// list of its own costs more than it saves.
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

#if _DEBUG
constexpr f32 clear_value[4]{0.5f, 0.5f, 0.5f, 1.f};
#else
constexpr f32 clear_value[4]{};
#endif

// NOTE (to myself): don't forget to #undef CONSTEXPR when you copy/paste this block of code!
#if USE_STL_VECTOR
#define CONSTEXPR
#else
#define CONSTEXPR constexpr
#endif

// The frame's render item data of a surface: the items the surface's camera chose, their views, their materials and
// the addresses of their per-object and material data.
struct GPassCache
{
    utl::vector<id::id_type> d3d12_render_item_ids;
    u32 descriptor_index_count{0};

    // NOTE: when adding new arrays, make sure to update resize().
    id::id_type *entity_ids{nullptr};
    id::id_type *submesh_gpu_ids{nullptr};
    id::id_type *material_ids{nullptr};
    ID3D12PipelineState **gpass_pipeline_states{nullptr};
    ID3D12PipelineState **depth_pipeline_states{nullptr};
    ID3D12RootSignature **root_signatures{nullptr};
    MaterialType::Type *material_types{nullptr};
    u32 **descriptor_indices{nullptr};
    u32 *texture_counts{nullptr};
    MaterialSurface **material_surfaces{nullptr};
    D3D12_GPU_VIRTUAL_ADDRESS *position_buffers{nullptr};
    D3D12_GPU_VIRTUAL_ADDRESS *element_buffers{nullptr};
    D3D12_INDEX_BUFFER_VIEW *index_buffer_views{nullptr};
    D3D_PRIMITIVE_TOPOLOGY *primitive_topologies{nullptr};
    u32 *elements_types{nullptr};
    D3D12_GPU_VIRTUAL_ADDRESS *per_object_data{nullptr};
    D3D12_GPU_VIRTUAL_ADDRESS *material_data{nullptr};

    // The job plan: the objects' data (the world matrices) and the materials' data (the material surface and the
    // texture descriptor indices) are filled by jobs.
    utl::vector<id::id_type> object_entity_ids; // one entry per object
    utl::vector<u32> item_objects;              // the item's object
    utl::vector<u32> material_offsets;          // the item's offset in the material data
    u8 *material_bytes{nullptr};                // the material data's base
    u8 *objects{nullptr};                       // the objects' data's base
    u32 object_jobs{0};
    u32 material_jobs{0};

    // The batches of the recording: the depth prepass's and the gpass's command lists.
    utl::vector<id3d12_graphics_command_list *> depth_lists;
    utl::vector<id3d12_graphics_command_list *> gpass_lists;
    u32 batch_count{0};

    constexpr auto items_cache(const u32 offset) const -> content::render_item::ItemsCache
    {
        return {
            .entity_ids = entity_ids + offset,
            .submesh_gpu_ids = submesh_gpu_ids + offset,
            .material_ids = material_ids + offset,
            .gpass_psos = gpass_pipeline_states + offset,
            .depth_psos = depth_pipeline_states + offset};
    }

    constexpr auto views_cache(const u32 offset) const -> content::submesh::ViewsCache
    {
        return {
            .position_buffers = position_buffers + offset,
            .element_buffers = element_buffers + offset,
            .index_buffer_views = index_buffer_views + offset,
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

    CONSTEXPR auto size() const -> u32
    {
        return static_cast<u32>(d3d12_render_item_ids.size());
    }

    CONSTEXPR auto clear() -> void
    {
        d3d12_render_item_ids.clear();
        descriptor_index_count = 0;
        // The job plan: a surface with nothing to draw contributes no jobs, and its data is not written.
        object_jobs = 0;
        material_jobs = 0;
        batch_count = 0;
        object_entity_ids.clear();
        objects = nullptr;
        material_bytes = nullptr;
    }

    CONSTEXPR auto resize() -> void
    {
        const u64 items_count{d3d12_render_item_ids.size()};
        _entity_ids.resize(items_count);
        _submesh_gpu_ids.resize(items_count);
        _material_ids.resize(items_count);
        _gpass_pipeline_states.resize(items_count);
        _depth_pipeline_states.resize(items_count);
        _root_signatures.resize(items_count);
        _material_types.resize(items_count);
        _descriptor_indices.resize(items_count);
        _texture_counts.resize(items_count);
        _material_surfaces.resize(items_count);
        _position_buffers.resize(items_count);
        _element_buffers.resize(items_count);
        _index_buffer_views.resize(items_count);
        _primitive_topologies.resize(items_count);
        _elements_types.resize(items_count);
        _per_object_data.resize(items_count);
        _material_data.resize(items_count);

        entity_ids = _entity_ids.data();
        submesh_gpu_ids = _submesh_gpu_ids.data();
        material_ids = _material_ids.data();
        gpass_pipeline_states = _gpass_pipeline_states.data();
        depth_pipeline_states = _depth_pipeline_states.data();
        root_signatures = _root_signatures.data();
        material_types = _material_types.data();
        descriptor_indices = _descriptor_indices.data();
        texture_counts = _texture_counts.data();
        material_surfaces = _material_surfaces.data();
        position_buffers = _position_buffers.data();
        element_buffers = _element_buffers.data();
        index_buffer_views = _index_buffer_views.data();
        primitive_topologies = _primitive_topologies.data();
        elements_types = _elements_types.data();
        per_object_data = _per_object_data.data();
        material_data = _material_data.data();
    }

  private:
    utl::vector<id::id_type> _entity_ids;
    utl::vector<id::id_type> _submesh_gpu_ids;
    utl::vector<id::id_type> _material_ids;
    utl::vector<ID3D12PipelineState *> _gpass_pipeline_states;
    utl::vector<ID3D12PipelineState *> _depth_pipeline_states;
    utl::vector<ID3D12RootSignature *> _root_signatures;
    utl::vector<MaterialType::Type> _material_types;
    utl::vector<u32 *> _descriptor_indices;
    utl::vector<u32> _texture_counts;
    utl::vector<MaterialSurface *> _material_surfaces;
    utl::vector<D3D12_GPU_VIRTUAL_ADDRESS> _position_buffers;
    utl::vector<D3D12_GPU_VIRTUAL_ADDRESS> _element_buffers;
    utl::vector<D3D12_INDEX_BUFFER_VIEW> _index_buffer_views;
    utl::vector<D3D_PRIMITIVE_TOPOLOGY> _primitive_topologies;
    utl::vector<u32> _elements_types;
    utl::vector<D3D12_GPU_VIRTUAL_ADDRESS> _per_object_data;
    utl::vector<D3D12_GPU_VIRTUAL_ADDRESS> _material_data;
};

// A surface's gpass: its render targets and its frame's render item data.
struct SurfaceGpass
{
    GPassCache cache;
    // Sized to the surface, and grown with it (never shrunk).
    D3D12RenderTexture main_buffer{};
    D3D12DepthBuffer depth_buffer{};
    math::u32v2 dimensions{initial_dimensions};

    auto release() -> void
    {
        main_buffer.release();
        depth_buffer.release();
        dimensions = initial_dimensions;
    }
};

// Indexed by the surface id, so that the surfaces can be prepared and recorded at the same time; unique_ptr: the
// references stay valid while the rendering thread grows the vector for a new surface.
utl::vector<std::unique_ptr<SurfaceGpass>> surface_gpasses;

auto surface_gpass(const SurfaceId surface_id) -> SurfaceGpass &
{
    const u32 index{id::index(surface_id)};
    if (index >= surface_gpasses.size())
    {
        surface_gpasses.resize(index + 1);
    }
    std::unique_ptr<SurfaceGpass> &gpass{surface_gpasses[index]};
    if (!gpass)
    {
        gpass = std::make_unique<SurfaceGpass>();
    }
    return *gpass;
}

// The frame's surface, which add_surface() made.
auto surface_gpass(const D3D12FrameInfo &d3d12_info) -> SurfaceGpass &
{
    const u32 index{id::index(SurfaceId{d3d12_info.surface_id})};
    assert(index < surface_gpasses.size() && surface_gpasses[index]);
    return *surface_gpasses[index];
}

auto create_buffers(SurfaceGpass &gpass, const math::u32v2 size) -> bool
{
    assert(size.x && size.y);
    gpass.main_buffer.release();
    gpass.depth_buffer.release();

    D3D12_RESOURCE_DESC desc{};
    desc.Alignment = 0; // NOTE: 0 is the same as 64KB (or 4MB for MSAA)
    desc.DepthOrArraySize = 1;
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    desc.Format = main_buffer_format;
    desc.Height = size.y;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.MipLevels = 0; // make space for all mip levels
    desc.SampleDesc = {.Count = 1, .Quality = 0};
    desc.Width = size.x;

    // Create the main buffer
    {
        D3D12TextureInitInfo info{};
        info.desc = &desc;
        info.initial_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        info.clear_value.Format = desc.Format;
        memcpy(&info.clear_value.Color, &clear_value[0], sizeof(clear_value));
        gpass.main_buffer = D3D12RenderTexture{info};
    }

    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    desc.Format = depth_buffer_format;
    desc.MipLevels = 1;

    // Create the depth buffer
    {
        D3D12TextureInitInfo info{};
        info.desc = &desc;
        info.initial_state = D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        info.clear_value.Format = desc.Format;
        info.clear_value.DepthStencil.Depth = 0.f;
        info.clear_value.DepthStencil.Stencil = 0;

        gpass.depth_buffer = D3D12DepthBuffer{info};
    }

    d3dx::set_name(gpass.main_buffer.resource(), L"GPass Main Buffer");
    d3dx::set_name(gpass.depth_buffer.resource(), L"GPass Depth Buffer");

    return gpass.main_buffer.resource() && gpass.depth_buffer.resource();
}

auto set_root_parameters(id3d12_graphics_command_list *const cmd_list, const GPassCache &cache, const u32 cache_index)
    -> void
{
    assert(cache_index < cache.size());

    const MaterialType::Type mtl_type{cache.material_types[cache_index]};
    switch (mtl_type)
    {
        case MaterialType::opaque:
        {
            using params = OpaqueRootParameter;
            cmd_list->SetGraphicsRootShaderResourceView(params::position_buffer, cache.position_buffers[cache_index]);
            cmd_list->SetGraphicsRootShaderResourceView(params::element_buffer, cache.element_buffers[cache_index]);
            cmd_list->SetGraphicsRootConstantBufferView(params::per_object_data, cache.per_object_data[cache_index]);
            cmd_list->SetGraphicsRootShaderResourceView(params::material_data, cache.material_data[cache_index]);
        }
        break;
    }
}

// Good boy!
#undef CONSTEXPR

// The depth prepass's draws of the items [begin, end).
auto record_depth_items(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &d3d12_info,
    const GPassCache &cache,
    const u32 begin,
    const u32 end) -> void
{
    ID3D12RootSignature *current_root_signature{nullptr};
    ID3D12PipelineState *current_pipeline_state{nullptr};

    for (u32 i{begin}; i < end; ++i)
    {
        if (current_root_signature != cache.root_signatures[i])
        {
            current_root_signature = cache.root_signatures[i];
            cmd_list->SetGraphicsRootSignature(current_root_signature);
            cmd_list->SetGraphicsRootConstantBufferView(
                OpaqueRootParameter::global_shader_data, d3d12_info.global_shader_data);
        }

        if (current_pipeline_state != cache.depth_pipeline_states[i])
        {
            current_pipeline_state = cache.depth_pipeline_states[i];
            cmd_list->SetPipelineState(current_pipeline_state);
        }

        set_root_parameters(cmd_list, cache, i);

        const D3D12_INDEX_BUFFER_VIEW &ibv{cache.index_buffer_views[i]};
        const u32 index_count{ibv.SizeInBytes >> (ibv.Format == DXGI_FORMAT_R16_UINT ? 1 : 2)};

        cmd_list->IASetIndexBuffer(&ibv);
        cmd_list->IASetPrimitiveTopology(cache.primitive_topologies[i]);
        cmd_list->DrawIndexedInstanced(index_count, 1, 0, 0, 0);
    }
}

// The gpass's draws of the items [begin, end).
auto record_gpass_items(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &d3d12_info,
    const GPassCache &cache,
    const u32 begin,
    const u32 end) -> void
{
    const u32 frame_index{d3d12_info.frame_index};
    const id::id_type light_culling_id{d3d12_info.light_culling_id};

    ID3D12RootSignature *current_root_signature{nullptr};
    ID3D12PipelineState *current_pipeline_state{nullptr};

    for (u32 i{begin}; i < end; ++i)
    {
        if (current_root_signature != cache.root_signatures[i])
        {
            using idx = OpaqueRootParameter;
            current_root_signature = cache.root_signatures[i];
            cmd_list->SetGraphicsRootSignature(current_root_signature);
            cmd_list->SetGraphicsRootConstantBufferView(idx::global_shader_data, d3d12_info.global_shader_data);
            cmd_list->SetGraphicsRootShaderResourceView(
                idx::directional_lights, light::non_cullable_light_buffer(frame_index));
            cmd_list->SetGraphicsRootShaderResourceView(
                idx::cullable_lights, light::cullable_light_buffer(frame_index));
            cmd_list->SetGraphicsRootShaderResourceView(
                idx::light_grid, delight::light_grid_opaque(light_culling_id, frame_index));
            cmd_list->SetGraphicsRootShaderResourceView(
                idx::light_index_list, delight::light_index_list_opaque(light_culling_id, frame_index));
        }

        if (current_pipeline_state != cache.gpass_pipeline_states[i])
        {
            current_pipeline_state = cache.gpass_pipeline_states[i];
            cmd_list->SetPipelineState(current_pipeline_state);
        }

        set_root_parameters(cmd_list, cache, i);

        const D3D12_INDEX_BUFFER_VIEW &ibv{cache.index_buffer_views[i]};
        const u32 index_count{ibv.SizeInBytes >> (ibv.Format == DXGI_FORMAT_R16_UINT ? 1 : 2)};

        cmd_list->IASetIndexBuffer(&ibv);
        cmd_list->IASetPrimitiveTopology(cache.primitive_topologies[i]);
        cmd_list->DrawIndexedInstanced(index_count, 1, 0, 0, 0);
    }
}

// True when every batch of the pass was recorded: a missing one means the pass cannot be executed.
auto batch_lists_valid(const utl::vector<id3d12_graphics_command_list *> &lists) -> bool
{
    for (const id3d12_graphics_command_list *const list : lists)
    {
        if (list == nullptr)
        {
            log::error(log::Category::d3d12, "A recording batch failed: the pass is skipped.");
            return false;
        }
    }
    return true;
}

// The batch's render targets: the frame's list cleared them, so the batch only binds them.
auto bind_render_targets_for_depth_prepass(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &d3d12_info) -> void
{
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv{surface_gpass(d3d12_info).depth_buffer.dsv()};
    cmd_list->OMSetRenderTargets(0, nullptr, 0, &dsv);
}

auto bind_render_targets_for_gpass(id3d12_graphics_command_list *const cmd_list, const D3D12FrameInfo &d3d12_info)
    -> void
{
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv{surface_gpass(d3d12_info).main_buffer.rtv(0)};
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv{surface_gpass(d3d12_info).depth_buffer.dsv()};
    cmd_list->OMSetRenderTargets(1, &rtv, 0, &dsv);
}

}

auto initialize() -> bool
{
    // Each surface's render targets are made by its first set_size().
    return true;
}

auto shutdown() -> void
{
    for (std::unique_ptr<SurfaceGpass> &gpass : surface_gpasses)
    {
        if (gpass)
        {
            gpass->release();
        }
    }
    surface_gpasses.clear();
}

auto add_surface(const SurfaceId surface_id) -> void
{
    [[maybe_unused]] const SurfaceGpass &gpass{surface_gpass(surface_id)};
}

auto remove_surface(const SurfaceId surface_id) -> void
{
    const u32 index{id::index(surface_id)};
    if (index >= surface_gpasses.size() || !surface_gpasses[index])
    {
        return;
    }
    surface_gpasses[index]->release();
    surface_gpasses[index].reset();
}

auto main_buffer(const D3D12FrameInfo &d3d12_info) -> const D3D12RenderTexture &
{
    return surface_gpass(d3d12_info).main_buffer;
}

auto depth_buffer(const D3D12FrameInfo &d3d12_info) -> const D3D12DepthBuffer &
{
    return surface_gpass(d3d12_info).depth_buffer;
}

auto set_size(const D3D12FrameInfo &d3d12_info) -> void
{
    SurfaceGpass &gpass{surface_gpass(d3d12_info)};
    math::u32v2 &d{gpass.dimensions};
    const math::u32v2 size{.x = d3d12_info.surface_width, .y = d3d12_info.surface_height};
    if (!gpass.main_buffer.resource() || size.x > d.x || size.y > d.y)
    {
        d = {.x = std::max(size.x, d.x), .y = std::max(size.y, d.y)};
        create_buffers(gpass, d);
    }
}

auto collect_render_items(const FrameInfo &info, const SurfaceId surface_id) -> u64
{
    GPassCache &cache{surface_gpass(surface_id).cache};
    cache.clear();
    // No camera (e.g. the SURFACES test) or nothing to draw.
    if (!id::is_valid(info.camera_entity) || !info.render_item_ids || !info.render_item_count)
    {
        return 0;
    }

    using namespace content;
    // The LOD expansion: the scene's items become the backend's items (a geometry can have several).
    render_item::get_d3d12_render_item_ids(info, cache.d3d12_render_item_ids);
    cache.resize();
    const u32 items_count{cache.size()};

    // The content is read under shared locks, so the surfaces read it at the same time. The items of a surface are
    // gathered in batches: the lock is taken per batch, not for the whole surface.
    //
    // The batches are not jobs: a batch's gather is a few microseconds, and waking a worker costs more (the fork
    // measured the same). The surfaces are the jobs.
    u32 descriptor_index_count{0};
    for (u32 begin{0}; begin < items_count; begin += collect_batch_size)
    {
        const u32 end{std::min(begin + collect_batch_size, items_count)};
        const u32 count{end - begin};
        const render_item::ItemsCache items_cache{cache.items_cache(begin)};
        render_item::get_items(&cache.d3d12_render_item_ids[begin], count, items_cache);

        const submesh::ViewsCache views_cache{cache.views_cache(begin)};
        submesh::get_views(items_cache.submesh_gpu_ids, count, views_cache);

        const material::MaterialsCache materials_cache{cache.materials_cache(begin)};
        u32 batch_index_count{0};
        material::get_materials(items_cache.material_ids, count, materials_cache, batch_index_count);
        descriptor_index_count += batch_index_count;
    }
    cache.descriptor_index_count = descriptor_index_count;

    // The constant buffer bytes the surface's items need: the material data and the per-object data. At most: every
    // item is its own object (the items of an entity share theirs).
    const u64 material_size{
        static_cast<u64>(items_count) * sizeof(MaterialSurface) +
        static_cast<u64>(cache.descriptor_index_count) * sizeof(u32)};
    return math::align_size_up<ConstantBuffer::alignment>(material_size) +
           static_cast<u64>(items_count) * per_object_stride;
}

// The objects' data of the objects [begin, end): the world matrices.
auto fill_objects(const D3D12FrameInfo &d3d12_info, const GPassCache &cache, const u32 begin, const u32 end) -> void
{
    const math::mat view_projection{d3d12_info.camera->view_projection()};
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
auto fill_materials(const GPassCache &cache, const u32 begin, const u32 end) -> void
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

auto prepare_render_frame(const D3D12FrameInfo &d3d12_info) -> void
{
    GPassCache &cache{surface_gpass(d3d12_info).cache};
    const u32 items_count{cache.size()};
    // No camera (e.g. the SURFACES test) or nothing to draw: collect_render_items() left the cache empty.
    if (!items_count || !d3d12_info.camera)
    {
        return;
    }

    ConstantBuffer &cbuffer{core::cbuffer()};
    const u32 size{items_count * sizeof(MaterialSurface) + cache.descriptor_index_count * sizeof(u32)};
    u32 *const material_data{static_cast<u32 *>(static_cast<void *>(cbuffer.allocate(size)))};
    cache.material_bytes = reinterpret_cast<u8 *>(material_data);
    cache.material_offsets.resize(items_count);
    u32 mtl_data_offset{0};

    for (u32 i{0}; i < items_count; ++i)
    {
        cache.material_offsets[i] = mtl_data_offset;
        cache.material_data[i] = cbuffer.gpu_address(material_data + mtl_data_offset);

        mtl_data_offset += sizeof(MaterialSurface) / sizeof(u32);
        const u32 texture_count{cache.texture_counts[i]};

        mtl_data_offset += texture_count;
    }

    assert(mtl_data_offset == size / sizeof(u32));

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
        cache.per_object_data[i] = cbuffer.gpu_address(object);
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
        fill_objects(d3d12_info, cache, 0, object_count);
        fill_materials(cache, 0, items_count);
    }
}

auto run_job(const D3D12FrameInfo &d3d12_info, u32 job) -> void
{
    GPassCache &cache{surface_gpass(d3d12_info).cache};
    if (job < cache.object_jobs)
    {
        const u32 begin{job * objects_per_job};
        const u32 object_count{static_cast<u32>(cache.object_entity_ids.size())};
        fill_objects(d3d12_info, cache, begin, std::min(begin + objects_per_job, object_count));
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

    // The recording's batches: the depth prepass's and the gpass's. Each batch is a command list of the calling
    // thread.
    const u32 batch_count{cache.batch_count};
    assert(job < 2 * batch_count);
    const bool is_gpass{job >= batch_count};
    const u32 batch{is_gpass ? job - batch_count : job};
    id3d12_graphics_command_list *const batch_list{
        core::begin_thread_command_list(d3d12_info.surface_width, d3d12_info.surface_height)};
    if (batch_list == nullptr)
    {
        return; // the batch stays empty and the pass is skipped
    }
    const u32 begin{batch * batch_size};
    const u32 end{std::min(begin + batch_size, cache.size())};
    // A marker can't span the frame's lists and the batches' (they are separate lists): each batch has its own.
    {
        const d3dx::ScopedMarker marker{batch_list, is_gpass ? L"GPass batch" : L"Depth prepass batch"};
        if (is_gpass)
        {
            bind_render_targets_for_gpass(batch_list, d3d12_info);
            record_gpass_items(batch_list, d3d12_info, cache, begin, end);
        }
        else
        {
            bind_render_targets_for_depth_prepass(batch_list, d3d12_info);
            record_depth_items(batch_list, d3d12_info, cache, begin, end);
        }
    }
    DXCall(batch_list->Close());
    (is_gpass ? cache.gpass_lists : cache.depth_lists)[batch] = batch_list;
}

auto item_count(const D3D12FrameInfo &d3d12_info) -> u32
{
    return surface_gpass(d3d12_info).cache.size();
}

auto draw_items(const D3D12FrameInfo &d3d12_info) -> DrawItems
{
    const GPassCache &cache{surface_gpass(d3d12_info).cache};
    const u32 count{cache.size()};
    return {
        .entity_ids = {cache.entity_ids, count},
        .position_buffers = {cache.position_buffers, count},
        .index_buffer_views = {cache.index_buffer_views, count},
        .primitive_topologies = {cache.primitive_topologies, count},
        .per_object_data = {cache.per_object_data, count}};
}

auto plan_jobs(const D3D12FrameInfo &d3d12_info) -> u32
{
    GPassCache &cache{surface_gpass(d3d12_info).cache};
    const u32 items_count{cache.size()};
    const u32 fill_jobs{cache.object_jobs + cache.material_jobs};
    cache.batch_count = 0;
    // Up to batch_size items, the draws are recorded on the frame thread: a command list of its own costs more than
    // it saves.
    if (!core::parallel_recording_enabled() || items_count <= batch_size)
    {
        return fill_jobs;
    }

    const u32 batch_count{(items_count + batch_size - 1) / batch_size};
    // The handles are cleared: a batch that is not recorded this frame must not be executed with the frame before's.
    cache.depth_lists.clear();
    cache.depth_lists.resize(batch_count, nullptr);
    cache.gpass_lists.clear();
    cache.gpass_lists.resize(batch_count, nullptr);
    cache.batch_count = batch_count;
    return fill_jobs + 2 * batch_count;
}

auto add_transitions_for_depth_prepass(d3dx::D3D12ResourceBarrier &barriers, const D3D12FrameInfo &d3d12_info) -> void
{
    const SurfaceGpass &gpass{surface_gpass(d3d12_info)};
    barriers.add(
        gpass.main_buffer.resource(),
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY);
    barriers.add(
        gpass.depth_buffer.resource(),
        D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_DEPTH_WRITE);
}

auto add_transitions_for_gpass(d3dx::D3D12ResourceBarrier &barriers, const D3D12FrameInfo &d3d12_info) -> void
{
    const SurfaceGpass &gpass{surface_gpass(d3d12_info)};
    barriers.add(
        gpass.main_buffer.resource(),
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_BARRIER_FLAG_END_ONLY);
    barriers.add(
        gpass.depth_buffer.resource(),
        D3D12_RESOURCE_STATE_DEPTH_WRITE,
        D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

auto add_transitions_for_post_process(d3dx::D3D12ResourceBarrier &barriers, const D3D12FrameInfo &d3d12_info) -> void
{
    const SurfaceGpass &gpass{surface_gpass(d3d12_info)};
    barriers.add(
        gpass.main_buffer.resource(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

auto set_render_targets_for_depth_prepass(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &d3d12_info) -> void
{
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv{surface_gpass(d3d12_info).depth_buffer.dsv()};
    cmd_list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 0.f, 0, 0, nullptr);
    cmd_list->OMSetRenderTargets(0, nullptr, 0, &dsv);
}

auto set_render_targets_for_gpass(id3d12_graphics_command_list *const cmd_list, const D3D12FrameInfo &d3d12_info)
    -> void
{
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv{surface_gpass(d3d12_info).main_buffer.rtv(0)};
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv{surface_gpass(d3d12_info).depth_buffer.dsv()};

    cmd_list->ClearRenderTargetView(rtv, clear_value, 0, nullptr);
    cmd_list->OMSetRenderTargets(1, &rtv, 0, &dsv);
}

// The depth prepass: the batches are recorded by the jobs, so the frame's list only queues them.
auto depth_prepass(id3d12_graphics_command_list *const cmd_list, const D3D12FrameInfo &d3d12_info) -> void
{
    const GPassCache &cache{surface_gpass(d3d12_info).cache};
    if (!cache.batch_count)
    {
        const d3dx::ScopedMarker marker{cmd_list, L"Depth prepass"};
        record_depth_items(cmd_list, d3d12_info, cache, 0, cache.size());
        return;
    }
    if (!batch_lists_valid(cache.depth_lists))
    {
        // A batch that failed to be recorded: the pass is skipped, not executed with a stale handle.
        return;
    }
    core::execute_thread_command_lists(cache.depth_lists.data(), cache.batch_count);
}

// The gpass: the batches are recorded by the jobs, so the frame's list only queues them.
auto render(id3d12_graphics_command_list *const cmd_list, const D3D12FrameInfo &d3d12_info) -> void
{
    const GPassCache &cache{surface_gpass(d3d12_info).cache};
    if (!cache.batch_count)
    {
        const d3dx::ScopedMarker marker{cmd_list, L"GPass"};
        record_gpass_items(cmd_list, d3d12_info, cache, 0, cache.size());
        return;
    }
    if (!batch_lists_valid(cache.gpass_lists))
    {
        // A batch that failed to be recorded: the pass is skipped, not executed with a stale handle.
        return;
    }
    core::execute_thread_command_lists(cache.gpass_lists.data(), cache.batch_count);
}
}
