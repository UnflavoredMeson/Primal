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

namespace primal::graphics::d3d12::gpass
{
namespace
{

constexpr math::u32v2 initial_dimensions{.x = 100, .y = 100};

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

    constexpr auto items_cache() const -> content::render_item::ItemsCache
    {
        return {
            .entity_ids = entity_ids,
            .submesh_gpu_ids = submesh_gpu_ids,
            .material_ids = material_ids,
            .gpass_psos = gpass_pipeline_states,
            .depth_psos = depth_pipeline_states};
    }

    constexpr auto views_cache() const -> content::submesh::ViewsCache
    {
        return {
            .position_buffers = position_buffers,
            .element_buffers = element_buffers,
            .index_buffer_views = index_buffer_views,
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

    CONSTEXPR auto size() const -> u32
    {
        return static_cast<u32>(d3d12_render_item_ids.size());
    }

    CONSTEXPR auto clear() -> void
    {
        d3d12_render_item_ids.clear();
        descriptor_index_count = 0;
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

    NAME_D3D12_OBJECT(gpass.main_buffer.resource(), L"GPass Main Buffer");
    NAME_D3D12_OBJECT(gpass.depth_buffer.resource(), L"GPass Depth Buffer");

    return gpass.main_buffer.resource() && gpass.depth_buffer.resource();
}

auto fill_per_object_data(const D3D12FrameInfo &d3d12_info, GPassCache &cache) -> void
{
    const u32 render_items_count{cache.size()};
    id::id_type current_entity_id{id::invalid_id};
    hlsl::PerObjectData *current_data_pointer{nullptr};

    ConstantBuffer &cbuffer{core::cbuffer()};

    for (u32 i{0}; i < render_items_count; ++i)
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
            const math::mat wvp{math::mul(world, d3d12_info.camera->view_projection())};
            math::store(data.WorldViewProjection, wvp);

            current_data_pointer = cbuffer.allocate<hlsl::PerObjectData>();
            memcpy(current_data_pointer, &data, sizeof(hlsl::PerObjectData));
        }

        assert(current_data_pointer);
        cache.per_object_data[i] = cbuffer.gpu_address(current_data_pointer);
    }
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

auto prepare(const D3D12FrameInfo &d3d12_info) -> void
{
    assert(d3d12_info.info && d3d12_info.camera);

    GPassCache &cache{surface_gpass(d3d12_info).cache};
    cache.clear();
    if (!d3d12_info.info->render_item_ids || !d3d12_info.info->render_item_count)
    {
        return;
    }

    using namespace content;
    render_item::get_d3d12_render_item_ids(*d3d12_info.info, cache.d3d12_render_item_ids);
    cache.resize();
    const u32 items_count{cache.size()};
    const render_item::ItemsCache items_cache{cache.items_cache()};
    render_item::get_items(cache.d3d12_render_item_ids.data(), items_count, items_cache);

    const submesh::ViewsCache views_cache{cache.views_cache()};
    submesh::get_views(items_cache.submesh_gpu_ids, items_count, views_cache);

    const material::MaterialsCache materials_cache{cache.materials_cache()};
    material::get_materials(items_cache.material_ids, items_count, materials_cache, cache.descriptor_index_count);

    ConstantBuffer &cbuffer{core::cbuffer()};
    const u32 size{items_count * sizeof(MaterialSurface) + cache.descriptor_index_count * sizeof(u32)};
    u32 *const material_data{static_cast<u32 *>(static_cast<void *>(cbuffer.allocate(size)))};
    u32 mtl_data_offset{0};

    for (u32 i{0}; i < items_count; ++i)
    {
        cache.material_data[i] = cbuffer.gpu_address(material_data + mtl_data_offset);

        memcpy(&material_data[mtl_data_offset], cache.material_surfaces[i], sizeof(MaterialSurface));
        mtl_data_offset += sizeof(MaterialSurface) / sizeof(u32);
        const u32 texture_count{cache.texture_counts[i]};

        if (texture_count)
        {
            memcpy(&material_data[mtl_data_offset], cache.descriptor_indices[i], texture_count * sizeof(u32));
            mtl_data_offset += texture_count;
        }
    }

    assert(mtl_data_offset == size / sizeof(u32));

    fill_per_object_data(d3d12_info, cache);
}

auto depth_prepass(id3d12_graphics_command_list *const cmd_list, const D3D12FrameInfo &d3d12_info) -> void
{
    const GPassCache &cache{surface_gpass(d3d12_info).cache};
    const u32 items_count{cache.size()};

    ID3D12RootSignature *current_root_signature{nullptr};
    ID3D12PipelineState *current_pipeline_state{nullptr};

    for (u32 i{0}; i < items_count; ++i)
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

auto render(id3d12_graphics_command_list *const cmd_list, const D3D12FrameInfo &d3d12_info) -> void
{
    const GPassCache &cache{surface_gpass(d3d12_info).cache};
    const u32 items_count{cache.size()};
    const u32 frame_index{d3d12_info.frame_index};
    const id::id_type light_culling_id{d3d12_info.light_culling_id};

    ID3D12RootSignature *current_root_signature{nullptr};
    ID3D12PipelineState *current_pipeline_state{nullptr};

    for (u32 i{0}; i < items_count; ++i)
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

}
