// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12UiPass.h"

#include "D3D12Content.h"
#include "D3D12Core.h"
#include "D3D12Helpers.h"
#include "D3D12Shaders.h"
#include "D3D12Surface.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "Graphics/UiDrawData.h"

#include <algorithm>
#include <cstring>

namespace primal::graphics::d3d12::ui_pass
{
namespace
{

struct UiRootParamIndices
{
    enum : u32
    {
        constants, // UiPassConstants (b0), root constants
        vertices,  // UiVertex structured buffer (t0)
        indices,   // 16-bit index byte-address buffer (t1)

        count
    };
};

constexpr u32 constant_count{sizeof(hlsl::UiPassConstants) / sizeof(u32)};
static_assert(constant_count == 8);

ID3D12RootSignature *ui_root_sig{nullptr};
ID3D12PipelineState *ui_pso{nullptr};

constexpr auto aligned(const u64 bytes) -> u64
{
    constexpr u64 alignment{D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT};
    return (bytes + alignment - 1) & ~(alignment - 1);
}

// The shader reads the indices in 4-byte words: an odd count gets one more index of room.
constexpr auto index_bytes(const u64 count) -> u64
{
    return ((count + 1) & ~u64{1}) * sizeof(ui_index);
}

auto create_pso() -> ID3D12PipelineState *
{
    assert(ui_root_sig);
    struct
    {
        d3dx::d3d12_pipeline_state_subobject_root_signature root_signature{ui_root_sig};
        d3dx::d3d12_pipeline_state_subobject_vs vs{shaders::get_engine_shader(graphics::EngineShader::ui_pass_vs)};
        d3dx::d3d12_pipeline_state_subobject_ps ps{shaders::get_engine_shader(graphics::EngineShader::ui_pass_ps)};
        d3dx::d3d12_pipeline_state_subobject_primitive_topology primitive_topology{
            D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE};
        d3dx::d3d12_pipeline_state_subobject_render_target_formats render_target_formats;
        d3dx::d3d12_pipeline_state_subobject_rasterizer rasterizer{d3dx::rasterizer_state.no_cull};
        d3dx::d3d12_pipeline_state_subobject_blend blend{d3dx::blend_state.alpha_blend};
    } stream;

    D3D12_RT_FORMAT_ARRAY rtf_array{};
    rtf_array.NumRenderTargets = 1;
    rtf_array.RTFormats[0] = D3D12Surface::default_back_buffer_format;
    stream.render_target_formats = rtf_array;
    return d3dx::create_pipeline_state(&stream, sizeof(stream));
}

// The clip rectangle in the surface's pixels, clamped to it and converted to D3D12's inclusive scissor; false when
// nothing of it is left.
auto scissor_of(const math::v4 &clip, const math::v2 &origin, const u32 width, const u32 height, D3D12_RECT &rect)
    -> bool
{
    const f32 left_f{std::max(clip.x - origin.x, 0.f)};
    const f32 top_f{std::max(clip.y - origin.y, 0.f)};
    const f32 right_f{std::min(clip.z - origin.x, static_cast<f32>(width))};
    const f32 bottom_f{std::min(clip.w - origin.y, static_cast<f32>(height))};
    if (!(right_f > left_f) || !(bottom_f > top_f))
    {
        return false;
    }
    const s32 left{static_cast<s32>(left_f)};
    const s32 top{static_cast<s32>(top_f)};
    const s32 right{static_cast<s32>(right_f)};
    const s32 bottom{static_cast<s32>(bottom_f)};
    if (right <= left || bottom <= top)
    {
        return false;
    }
    // The clip rectangle's right and bottom are exclusive, and so are D3D12's scissor rectangle's.
    rect = {.left = left, .top = top, .right = right, .bottom = bottom};
    return true;
}

}

auto initialize() -> bool
{
    using idx = UiRootParamIndices;
    d3dx::D3D12RootParameter parameters[idx::count]{};
    parameters[idx::constants].as_constants(constant_count, D3D12_SHADER_VISIBILITY_ALL, 0);
    parameters[idx::vertices].as_srv(D3D12_SHADER_VISIBILITY_VERTEX, 0);
    parameters[idx::indices].as_srv(D3D12_SHADER_VISIBILITY_VERTEX, 1);

    const D3D12_STATIC_SAMPLER_DESC samplers[]{
        d3dx::static_sampler(d3dx::sampler_state.static_linear, 0, 0, D3D12_SHADER_VISIBILITY_PIXEL),
    };

    // default_flags keeps CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED: the pixel shader samples ResourceDescriptorHeap.
    d3dx::D3D12RootSignatureDesc root_signature{
        &parameters[0],
        _countof(parameters),
        d3dx::D3D12RootSignatureDesc::default_flags,
        &samplers[0],
        _countof(samplers)};
    root_signature.Flags &=
        ~(D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
          D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS);
    ui_root_sig = root_signature.create();
    if (!ui_root_sig)
    {
        return false;
    }
    d3dx::set_name(ui_root_sig, L"UI Pass Root Signature");

    ui_pso = create_pso();
    assert(ui_pso);
    if (ui_pso)
    {
        d3dx::set_name(ui_pso, L"UI Pass Pipeline State Object");
    }
    return ui_pso != nullptr;
}

auto shutdown() -> void
{
    core::release(ui_root_sig);
    core::release(ui_pso);
}

auto recreate_pipelines() -> bool
{
    ID3D12PipelineState *const replacement{create_pso()};
    if (!replacement)
    {
        log::error(log::Category::d3d12, "Failed to rebuild the UI pass pipeline state object");
        return false;
    }

    d3dx::set_name(replacement, L"Reloaded UI Pass Pipeline State Object");
    core::deferred_release(ui_pso);
    ui_pso = replacement;
    return true;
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
        bytes += aligned(list.vertices.size_bytes()) + aligned(index_bytes(list.indices.size()));
    }
    return bytes;
}

auto record(
    id3d12_graphics_command_list *const cmd_list,
    const UiDrawData &ui,
    const D3D12FrameInfo &d3d12_info,
    const D3D12_CPU_DESCRIPTOR_HANDLE target_rtv) -> void
{
    // No pipeline state object: a shader reload failed to make one (logged there); the UI sits out until the next.
    if (ui.lists.empty() || !ui_pso)
    {
        return;
    }

    const u32 width{d3d12_info.surface_width};
    const u32 height{d3d12_info.surface_height};
    const math::v2 origin{ui.display_position};
    const math::v2 size{
        .x = ui.display_size.x > 0.f ? ui.display_size.x : static_cast<f32>(width),
        .y = ui.display_size.y > 0.f ? ui.display_size.y : static_cast<f32>(height)};
    // Pixels to clip space: x from left to right, y from top (+1) to bottom (-1).
    const math::v2 scale{.x = 2.f / size.x, .y = -2.f / size.y};
    const math::v2 translate{.x = -1.f - origin.x * scale.x, .y = 1.f - origin.y * scale.y};

    cmd_list->SetGraphicsRootSignature(ui_root_sig);
    cmd_list->SetPipelineState(ui_pso);
    cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd_list->OMSetRenderTargets(1, &target_rtv, 1, nullptr);
    const D3D12_VIEWPORT viewport{
        .TopLeftX = 0.f,
        .TopLeftY = 0.f,
        .Width = static_cast<f32>(width),
        .Height = static_cast<f32>(height),
        .MinDepth = 0.f,
        .MaxDepth = 1.f};
    cmd_list->RSSetViewports(1, &viewport);

    using idx = UiRootParamIndices;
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
        cmd_list->SetGraphicsRootShaderResourceView(idx::vertices, cbuffer.gpu_address(vertices));
        cmd_list->SetGraphicsRootShaderResourceView(idx::indices, cbuffer.gpu_address(indices));

        for (const UiDrawCommand &command : list.commands)
        {
            D3D12_RECT scissor{};
            if (command.index_count == 0 || !scissor_of(command.clip_rect, origin, width, height, scissor))
            {
                continue;
            }
            u32 texture_index{0};
            if (id::is_valid(command.surface_id))
            {
                // A surface cannot sample itself.
                texture_index = command.surface_id == d3d12_info.surface_id
                                    ? u32_invalid_id
                                    : core::offscreen_surface_srv(SurfaceId{command.surface_id});
                if (texture_index == u32_invalid_id)
                {
                    continue;
                }
            }
            else
            {
                assert(id::is_valid(command.texture_id));
                if (!id::is_valid(command.texture_id))
                {
                    continue;
                }
                const id::id_type texture_id{command.texture_id};
                content::texture::get_descriptor_indices(&texture_id, 1, &texture_index);
            }
            assert(
                command.index_offset <= list.indices.size() &&
                command.index_count <= list.indices.size() - command.index_offset);
            const hlsl::UiPassConstants constants{
                .Scale = scale,
                .Translate = translate,
                .TextureIndex = texture_index,
                .VertexOffset = command.vertex_offset,
                .IndexOffset = command.index_offset,
                .Padding = 0};
            cmd_list->SetGraphicsRoot32BitConstants(idx::constants, constant_count, &constants, 0);
            cmd_list->RSSetScissorRects(1, &scissor);
            cmd_list->DrawInstanced(command.index_count, 1, 0, 0);
        }
    }
}

}
