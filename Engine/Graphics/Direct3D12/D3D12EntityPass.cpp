// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12EntityPass.h"

#include "D3D12Core.h"
#include "D3D12GPass.h"
#include "D3D12Helpers.h"
#include "D3D12Resources.h"
#include "D3D12Shaders.h"
#include "D3D12Surface.h"
#include "Graphics/Picking.h"
#include "Graphics/Shaders/SharedTypes.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace primal::graphics::d3d12::entity_pass
{
namespace
{

constexpr DXGI_FORMAT id_format{DXGI_FORMAT_R32_UINT};
constexpr size_t topology_type_count{D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE + 1};

struct IdRootParamIndices
{
    enum : u32
    {
        per_object_data, // b0
        position_buffer, // t0

        count
    };
};

constexpr u32 outline_constant_count{sizeof(hlsl::OutlineConstants) / sizeof(u32)};

struct Pick
{
    id::id_type surface_id{id::invalid_id};
    u32 x{0};
    u32 y{0};
    pick_callback callback;
    ID3D12Resource *buffer{nullptr};
    u32 frame_index{u32_invalid_id}; // the frame that draws it; u32_invalid_id until one does
    bool failed{false};              // an earlier buffer creation failed
};

// The outlined shape of a surface. Grown with it, never shrunk.
struct OutlineShape
{
    D3D12RenderTexture ids;
    math::u32v2 size{};
};

using topology_psos = std::array<ID3D12PipelineState *, topology_type_count>;

ID3D12RootSignature *id_root_sig{nullptr};
ID3D12RootSignature *outline_root_sig{nullptr};
topology_psos pick_psos{};  // with a depth test: the nearest mesh wins
topology_psos shape_psos{}; // without: the whole shape, wherever it stands
ID3D12PipelineState *outline_pso{nullptr};

// One pixel, which every pick is drawn into.
D3D12RenderTexture pick_ids;
D3D12DepthBuffer pick_depth;

std::vector<Pick> picks;
std::vector<Pick> finished_picks;
utl::vector<std::unique_ptr<OutlineShape>> shapes; // by the surface id's index
utl::vector<u32> outlined_items;                   // kept between frames (no allocation)

auto texture_desc(const DXGI_FORMAT format, const D3D12_RESOURCE_FLAGS flags, const math::u32v2 size)
    -> D3D12_RESOURCE_DESC
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = size.x;
    desc.Height = size.y;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc = {.Count = 1, .Quality = 0};
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = flags;
    return desc;
}

auto create_id_texture(const math::u32v2 size, const D3D12_RESOURCE_STATES state) -> D3D12RenderTexture
{
    D3D12_RESOURCE_DESC desc{texture_desc(id_format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, size)};
    D3D12TextureInitInfo info{};
    info.desc = &desc;
    info.initial_state = state;
    info.clear_value.Format = id_format; // to 0: no mesh
    return D3D12RenderTexture{info};
}

auto create_pick_targets() -> bool
{
    pick_ids = create_id_texture({.x = 1, .y = 1}, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_RESOURCE_DESC desc{
        texture_desc(gpass::depth_buffer_format, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, {.x = 1, .y = 1})};
    D3D12TextureInitInfo info{};
    info.desc = &desc;
    info.initial_state = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    info.clear_value.Format = desc.Format; // to 0: the farthest, as depth is reversed
    pick_depth = D3D12DepthBuffer{info};
    if (!pick_ids.resource() || !pick_depth.resource())
    {
        return false;
    }
    d3dx::set_name(pick_ids.resource(), L"Pick Ids");
    d3dx::set_name(pick_depth.resource(), L"Pick Depth");
    return true;
}

auto create_root_signatures() -> bool
{
    using idx = IdRootParamIndices;
    d3dx::D3D12RootParameter id_parameters[idx::count]{};
    id_parameters[idx::per_object_data].as_cbv(D3D12_SHADER_VISIBILITY_ALL, 0);
    id_parameters[idx::position_buffer].as_srv(D3D12_SHADER_VISIBILITY_VERTEX, 0);
    d3dx::D3D12RootSignatureDesc id_desc{&id_parameters[0], _countof(id_parameters)};
    id_desc.Flags &=
        ~(D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
          D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS);
    id_root_sig = id_desc.create();

    d3dx::D3D12RootParameter outline_parameters[1]{};
    outline_parameters[0].as_constants(outline_constant_count, D3D12_SHADER_VISIBILITY_PIXEL, 0);
    d3dx::D3D12RootSignatureDesc outline_desc{&outline_parameters[0], _countof(outline_parameters)};
    outline_desc.Flags &= ~D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS;
    outline_root_sig = outline_desc.create();
    if (!id_root_sig || !outline_root_sig)
    {
        return false;
    }
    d3dx::set_name(id_root_sig, L"Entity Id Root Signature");
    d3dx::set_name(outline_root_sig, L"Outline Root Signature");
    return true;
}

auto one_target(const DXGI_FORMAT format) -> D3D12_RT_FORMAT_ARRAY
{
    D3D12_RT_FORMAT_ARRAY formats{};
    formats.NumRenderTargets = 1;
    formats.RTFormats[0] = format;
    return formats;
}

auto create_id_pso(const D3D12_PRIMITIVE_TOPOLOGY_TYPE topology, const bool is_pick) -> ID3D12PipelineState *
{
    d3dx::D3D12PipelineStateSubobjectStream stream{};
    stream.root_signature = id_root_sig;
    stream.vs = shaders::get_engine_shader(graphics::EngineShader::entity_id_vs);
    stream.ps = shaders::get_engine_shader(graphics::EngineShader::entity_id_ps);
    stream.primitive_topology = topology;
    stream.rasterizer = d3dx::rasterizer_state.backface_cull; // as the gpass draws them
    stream.render_target_formats = one_target(id_format);
    if (is_pick)
    {
        stream.depth_stencil1 = d3dx::depth_state.reversed;
        stream.depth_stencil_format = gpass::depth_buffer_format;
    }
    ID3D12PipelineState *const pso{d3dx::create_pipeline_state(&stream, sizeof(stream))};
    if (pso)
    {
        d3dx::set_name(pso, is_pick ? L"Pick Pipeline State Object" : L"Outline Shape Pipeline State Object");
    }
    return pso;
}

auto create_outline_pso() -> ID3D12PipelineState *
{
    D3D12_BLEND_DESC blend{d3dx::blend_state.alpha_blend};
    // Where the picture is empty its alpha can be 0, and the UI blends by it: the line is opaque there too.
    blend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    d3dx::D3D12PipelineStateSubobjectStream stream{};
    stream.root_signature = outline_root_sig;
    stream.vs = shaders::get_engine_shader(graphics::EngineShader::fullscreen_triangle_vs);
    stream.ps = shaders::get_engine_shader(graphics::EngineShader::outline_ps);
    stream.primitive_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    stream.blend = blend;
    stream.render_target_formats = one_target(D3D12Surface::default_back_buffer_format);
    ID3D12PipelineState *const pso{d3dx::create_pipeline_state(&stream, sizeof(stream))};
    if (pso)
    {
        d3dx::set_name(pso, L"Outline Pipeline State Object");
    }
    return pso;
}

auto topology_type_of(const D3D_PRIMITIVE_TOPOLOGY topology) -> D3D12_PRIMITIVE_TOPOLOGY_TYPE
{
    switch (topology)
    {
        case D3D_PRIMITIVE_TOPOLOGY_POINTLIST: return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
        case D3D_PRIMITIVE_TOPOLOGY_LINELIST:
        case D3D_PRIMITIVE_TOPOLOGY_LINESTRIP: return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        default: return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    }
}

auto get_id_pso(const D3D12_PRIMITIVE_TOPOLOGY_TYPE topology, const bool is_pick) -> ID3D12PipelineState *
{
    ID3D12PipelineState *&pso{(is_pick ? pick_psos : shape_psos)[static_cast<size_t>(topology)]};
    if (!pso)
    {
        pso = create_id_pso(topology, is_pick);
    }
    return pso;
}

// Releases the ones that are left, now or once no frame uses them. They are made again when they are needed.
template <class Release>
auto release_psos(const Release &release) -> void
{
    for (topology_psos *const psos : {&pick_psos, &shape_psos})
    {
        for (ID3D12PipelineState *&pso : *psos)
        {
            release(pso);
        }
    }
    release(outline_pso);
}

// False: the next frame that renders the surface tries again.
auto create_buffer(Pick &pick) -> bool
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc = {.Count = 1, .Quality = 0};
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    const HRESULT hr{core::device()->CreateCommittedResource(
        &d3dx::heap_properties.readback_heap,
        D3D12_HEAP_FLAG_NONE,
        &desc,
        D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,
        IID_PPV_ARGS(&pick.buffer))};
    if (SUCCEEDED(hr))
    {
        d3dx::set_name(pick.buffer, L"Pick Buffer");
        return true;
    }
    pick.buffer = nullptr;
    if (pick.failed)
    {
        log::error(
            log::Category::d3d12,
            "Creating the pick buffer for surface {} failed: 0x{:08x}",
            pick.surface_id,
            static_cast<u32>(hr));
    }
    pick.failed = true;
    return false;
}

auto draw_item(
    id3d12_graphics_command_list *const cmd_list,
    const gpass::DrawItems &items,
    const u32 index,
    const bool is_pick) -> void
{
    const D3D_PRIMITIVE_TOPOLOGY topology{items.primitive_topologies[index]};
    ID3D12PipelineState *const pso{get_id_pso(topology_type_of(topology), is_pick)};
    if (!pso)
    {
        return;
    }
    const D3D12_INDEX_BUFFER_VIEW &ibv{items.index_buffer_views[index]};
    const u32 index_count{ibv.SizeInBytes >> (ibv.Format == DXGI_FORMAT_R16_UINT ? 1 : 2)};
    cmd_list->SetPipelineState(pso);
    cmd_list->SetGraphicsRootConstantBufferView(IdRootParamIndices::per_object_data, items.per_object_data[index]);
    cmd_list->SetGraphicsRootShaderResourceView(IdRootParamIndices::position_buffer, items.position_buffers[index]);
    cmd_list->IASetIndexBuffer(&ibv);
    cmd_list->IASetPrimitiveTopology(topology);
    cmd_list->DrawIndexedInstanced(index_count, 1, 0, 0, 0);
}

auto set_viewport(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &info,
    const math::v2 origin,
    const D3D12_RECT &scissor) -> void
{
    const D3D12_VIEWPORT viewport{
        .TopLeftX = origin.x,
        .TopLeftY = origin.y,
        .Width = static_cast<f32>(info.surface_width),
        .Height = static_cast<f32>(info.surface_height),
        .MinDepth = 0.f,
        .MaxDepth = 1.f};
    cmd_list->RSSetViewports(1, &viewport);
    cmd_list->RSSetScissorRects(1, &scissor);
}

// The surface's picture, moved so that the pick's pixel is the one of the target.
auto record_pick(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &info,
    const gpass::DrawItems &items,
    const Pick &pick) -> void
{
    const d3dx::ScopedMarker marker{cmd_list, L"Pick"};
    d3dx::transition_resource(
        cmd_list, pick_ids.resource(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv{pick_ids.rtv(0)};
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv{pick_depth.dsv()};
    constexpr f32 no_mesh[4]{};
    cmd_list->ClearRenderTargetView(rtv, &no_mesh[0], 0, nullptr);
    cmd_list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.f, 0, 0, nullptr);
    // A pixel outside of the surface has nothing.
    if (pick.x < info.surface_width && pick.y < info.surface_height)
    {
        cmd_list->OMSetRenderTargets(1, &rtv, 0, &dsv);
        set_viewport(cmd_list, info, {.x = -static_cast<f32>(pick.x), .y = -static_cast<f32>(pick.y)}, {0, 0, 1, 1});
        cmd_list->SetGraphicsRootSignature(id_root_sig);
        for (u32 i{0}; i < items.entity_ids.size(); ++i)
        {
            draw_item(cmd_list, items, i, true);
        }
    }
    d3dx::transition_resource(
        cmd_list, pick_ids.resource(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);

    D3D12_TEXTURE_COPY_LOCATION destination{};
    destination.pResource = pick.buffer;
    destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.PlacedFootprint.Footprint = {
        .Format = id_format, .Width = 1, .Height = 1, .Depth = 1, .RowPitch = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = pick_ids.resource();
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    source.SubresourceIndex = 0;
    cmd_list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
}

}

auto initialize() -> bool
{
    return create_root_signatures() && create_pick_targets() && recreate_pipelines();
}

auto shutdown() -> void
{
    // Picks still waiting are dropped without their callbacks.
    for (std::vector<Pick> *const list : {&picks, &finished_picks})
    {
        for (Pick &pick : *list)
        {
            core::release(pick.buffer);
        }
        list->clear();
    }
    shapes.clear();
    pick_ids.release();
    pick_depth.release();
    release_psos([](ID3D12PipelineState *&pso) { core::release(pso); });
    core::release(id_root_sig);
    core::release(outline_root_sig);
}

auto recreate_pipelines() -> bool
{
    release_psos([](ID3D12PipelineState *&pso) { core::deferred_release(pso); });
    outline_pso = create_outline_pso();
    if (!outline_pso || !get_id_pso(D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, true) ||
        !get_id_pso(D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, false))
    {
        log::error(log::Category::d3d12, "Failed to build the pick and outline pipeline state objects");
        return false;
    }
    return true;
}

auto request_pick(const SurfaceId surface_id, const u32 x, const u32 y, pick_callback callback) -> void
{
    picks.push_back({.surface_id = surface_id, .x = x, .y = y, .callback = std::move(callback)});
}

auto remove_surface(const SurfaceId surface_id) -> void
{
    std::erase_if(
        picks,
        [surface_id](Pick &pick)
        {
            if (pick.surface_id != surface_id)
            {
                return false;
            }
            core::release(pick.buffer);
            return true;
        });
    if (const u32 index{id::index(surface_id)}; index < shapes.size())
    {
        shapes[index].reset();
    }
}

auto collect_finished_picks(const u32 frame_index) -> void
{
    assert(finished_picks.empty());
    for (Pick &pick : picks)
    {
        if (pick.frame_index == frame_index)
        {
            finished_picks.push_back(std::move(pick));
        }
    }
    std::erase_if(picks, [frame_index](const Pick &pick) { return pick.frame_index == frame_index; });
}

auto call_finished_picks() -> void
{
    for (Pick &pick : finished_picks)
    {
        id::id_type entity{id::invalid_id};
        constexpr D3D12_RANGE read_range{0, sizeof(u32)};
        void *data{nullptr};
        if (SUCCEEDED(pick.buffer->Map(0, &read_range, &data)))
        {
            // The shader adds 1, so that 0 is no mesh.
            const u32 value{*static_cast<const u32 *>(data)};
            entity = value != 0 ? id::id_type{value - 1} : id::invalid_id;
            constexpr D3D12_RANGE written{0, 0};
            pick.buffer->Unmap(0, &written);
        }
        core::release(pick.buffer);
        pick.callback(entity);
    }
    finished_picks.clear();
}

auto prepare(const D3D12FrameInfo &info, const Outline &outline) -> void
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
    if (shape.ids.resource() && info.surface_width <= shape.size.x && info.surface_height <= shape.size.y)
    {
        return;
    }
    shape.size = {.x = std::max(info.surface_width, shape.size.x), .y = std::max(info.surface_height, shape.size.y)};
    shape.ids = create_id_texture(shape.size, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    d3dx::set_name(shape.ids.resource(), L"Outline Shape");
}

auto record_picks(id3d12_graphics_command_list *const cmd_list, const D3D12FrameInfo &info) -> void
{
    for (Pick &pick : picks)
    {
        if (pick.surface_id == info.surface_id && pick.frame_index == u32_invalid_id && create_buffer(pick))
        {
            record_pick(cmd_list, info, gpass::draw_items(info), pick);
            pick.frame_index = info.frame_index;
        }
    }
}

auto record_outline(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &info,
    const Outline &outline,
    const D3D12_CPU_DESCRIPTOR_HANDLE target_rtv) -> void
{
    const gpass::DrawItems items{gpass::draw_items(info)};
    find_outlined_items(items.entity_ids, outline.entities, outlined_items);
    if (outlined_items.empty() || !outline_pso)
    {
        return;
    }
    const OutlineShape &shape{*shapes[id::index(SurfaceId{info.surface_id})]};
    if (!shape.ids.resource())
    {
        return;
    }

    const d3dx::ScopedMarker marker{cmd_list, L"Outline"};
    // The shape.
    d3dx::transition_resource(
        cmd_list, shape.ids.resource(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_CPU_DESCRIPTOR_HANDLE ids_rtv{shape.ids.rtv(0)};
    constexpr f32 no_mesh[4]{};
    cmd_list->ClearRenderTargetView(ids_rtv, &no_mesh[0], 0, nullptr);
    cmd_list->OMSetRenderTargets(1, &ids_rtv, 0, nullptr);
    set_viewport(
        cmd_list, info, {}, {0, 0, static_cast<s32>(info.surface_width), static_cast<s32>(info.surface_height)});
    cmd_list->SetGraphicsRootSignature(id_root_sig);
    for (const u32 item : outlined_items)
    {
        draw_item(cmd_list, items, item, false);
    }
    d3dx::transition_resource(
        cmd_list, shape.ids.resource(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    // The line around it, over the picture.
    const hlsl::OutlineConstants constants{
        .Color = outline.color,
        .SurfaceSize = {.x = info.surface_width, .y = info.surface_height},
        .IdTextureIndex = shape.ids.srv().index,
        .Padding = 0};
    cmd_list->OMSetRenderTargets(1, &target_rtv, 0, nullptr);
    cmd_list->SetGraphicsRootSignature(outline_root_sig);
    cmd_list->SetPipelineState(outline_pso);
    cmd_list->SetGraphicsRoot32BitConstants(0, outline_constant_count, &constants, 0);
    cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd_list->DrawInstanced(3, 1, 0, 0);
}

}
