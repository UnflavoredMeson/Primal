// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12LightCulling.h"

#include "D3D12Core.h"
#include "D3D12GPass.h"
#include "D3D12Light.h"
#include "D3D12Resources.h"
#include "D3D12Shaders.h"
#include "Graphics/Camera.h"
#include "Graphics/Lights.h"
#include "Graphics/Shaders/SharedTypes.h"

#include <array>
#include <bit>
#include <cstring>

namespace primal::graphics::d3d12::delight
{
namespace
{

struct LightCullingRootParameter
{
    enum Parameter : u32
    {
        global_shader_data,
        constants,
        frustums_out_or_index_counter,
        frustums_in,
        culling_info,
        bounding_spheres,
        light_grid_opaque,
        light_index_list_opaque,

        count
    };
};

struct CullingParameters
{
    D3D12Buffer frustums;
    D3D12Buffer light_grid_and_index_list;
    UavClearableBuffer light_index_counter;
    hlsl::LightCullingDispatchParameters grid_frustums_dispatch_params{};
    hlsl::LightCullingDispatchParameters light_culling_dispatch_params{};
    u32 frustum_count{0};
    u32 view_width{0};
    u32 view_height{0};
    math::m4x4 projection{}; // that the grid frustums were computed for
    // Set by prepare() after a resize or a change of the projection: cull_lights() computes the grid frustums again
    // first.
    bool frustums_changed{false};
    D3D12_GPU_VIRTUAL_ADDRESS light_index_list_opaque_buffer{0};
    // NOTE: initialize has_lights with 'true' so that the culling shader
    //       is run at least once in order to clear the buffer.
    bool has_lights{true};
};

struct LightCuller
{
    CullingParameters cullers[frame_buffer_count]{};
};

ID3D12RootSignature *light_culling_root_signature{nullptr};
ID3D12PipelineState *grid_frustum_pso{nullptr};
ID3D12PipelineState *light_culling_pso{nullptr};
utl::free_list<LightCuller> light_cullers;

auto create_root_signatures() -> bool
{
    assert(!light_culling_root_signature);
    using param = LightCullingRootParameter;
    d3dx::D3D12RootParameter parameters[param::count]{};
    parameters[param::global_shader_data].as_cbv(D3D12_SHADER_VISIBILITY_ALL, 0);
    parameters[param::constants].as_cbv(D3D12_SHADER_VISIBILITY_ALL, 1);
    parameters[param::frustums_out_or_index_counter].as_uav(D3D12_SHADER_VISIBILITY_ALL, 0);
    parameters[param::frustums_in].as_srv(D3D12_SHADER_VISIBILITY_ALL, 0);
    parameters[param::culling_info].as_srv(D3D12_SHADER_VISIBILITY_ALL, 1);
    parameters[param::bounding_spheres].as_srv(D3D12_SHADER_VISIBILITY_ALL, 2);
    parameters[param::light_grid_opaque].as_uav(D3D12_SHADER_VISIBILITY_ALL, 1);
    parameters[param::light_index_list_opaque].as_uav(D3D12_SHADER_VISIBILITY_ALL, 3);

    light_culling_root_signature = d3dx::D3D12RootSignatureDesc{&parameters[0], _countof(parameters)}.create();
    d3dx::set_name(light_culling_root_signature, L"Light Culling Root Signature");

    return light_culling_root_signature;
}

auto create_psos() -> bool
{
    assert(!grid_frustum_pso && !light_culling_pso);
    struct
    {
        d3dx::d3d12_pipeline_state_subobject_root_signature root_signature{light_culling_root_signature};
        d3dx::d3d12_pipeline_state_subobject_cs cs{
            shaders::get_engine_shader(graphics::EngineShader::grid_frustums_cs)};
    } grid_stream;
    grid_frustum_pso = d3dx::create_pipeline_state(&grid_stream, sizeof(grid_stream));
    d3dx::set_name(grid_frustum_pso, L"Grid Frustums PSO");

    struct
    {
        d3dx::d3d12_pipeline_state_subobject_root_signature root_signature{light_culling_root_signature};
        d3dx::d3d12_pipeline_state_subobject_cs cs{
            shaders::get_engine_shader(graphics::EngineShader::light_culling_cs)};
    } culling_stream;
    light_culling_pso = d3dx::create_pipeline_state(&culling_stream, sizeof(culling_stream));
    d3dx::set_name(light_culling_pso, L"Light Culling PSO");

    return grid_frustum_pso && light_culling_pso;
}

auto create_replacement_psos(ID3D12PipelineState *&grid_pso, ID3D12PipelineState *&culling_pso) -> bool
{
    struct
    {
        d3dx::d3d12_pipeline_state_subobject_root_signature root_signature{light_culling_root_signature};
        d3dx::d3d12_pipeline_state_subobject_cs cs{
            shaders::get_engine_shader(graphics::EngineShader::grid_frustums_cs)};
    } grid_stream;
    grid_pso = d3dx::create_pipeline_state(&grid_stream, sizeof(grid_stream));

    struct
    {
        d3dx::d3d12_pipeline_state_subobject_root_signature root_signature{light_culling_root_signature};
        d3dx::d3d12_pipeline_state_subobject_cs cs{
            shaders::get_engine_shader(graphics::EngineShader::light_culling_cs)};
    } culling_stream;
    culling_pso = d3dx::create_pipeline_state(&culling_stream, sizeof(culling_stream));
    return grid_pso && culling_pso;
}

auto resize_buffers(CullingParameters &culler) -> void
{
    const math::u32v2 tiles{graphics::light::tile_count(culler.view_width, culler.view_height)};
    const u32 frustum_count{tiles.x * tiles.y};

    const u32 frustums_buffer_size{sizeof(hlsl::Frustum) * frustum_count};
    // The light grid and the index list share the buffer; the index list starts at a 16-byte offset.
    const u32 light_grid_buffer_size{
        static_cast<u32>(math::align_size_up<sizeof(math::v4)>(graphics::light::light_grid_bytes(tiles)))};
    const u32 light_index_list_buffer_size{
        static_cast<u32>(math::align_size_up<sizeof(math::v4)>(graphics::light::index_list_bytes(tiles)))};
    const u32 light_grid_and_index_list_buffer_size{light_grid_buffer_size + light_index_list_buffer_size};

    D3D12BufferInitInfo info{};
    info.alignment = sizeof(math::v4);
    info.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    if (frustums_buffer_size > culler.frustums.size())
    {
        info.size = frustums_buffer_size;
        culler.frustums = D3D12Buffer{info, false};
        d3dx::set_name(culler.frustums.buffer(), L"Light Grid Frustums Buffer - count", frustum_count);
    }

    if (light_grid_and_index_list_buffer_size > culler.light_grid_and_index_list.size())
    {
        info.size = light_grid_and_index_list_buffer_size;
        culler.light_grid_and_index_list = D3D12Buffer{info, false};
        // The culling shader clears it. Without lights to cull it wouldn't run, and the pixel shaders would read lights
        // from anywhere.
        culler.has_lights = true;

        const D3D12_GPU_VIRTUAL_ADDRESS light_grid_opaque_buffer{culler.light_grid_and_index_list.gpu_address()};
        culler.light_index_list_opaque_buffer = light_grid_opaque_buffer + light_grid_buffer_size;
        d3dx::set_name(
            culler.light_grid_and_index_list.buffer(),
            L"Light Grid and Index List Buffer - size",
            light_grid_and_index_list_buffer_size);

        if (!culler.light_index_counter.buffer())
        {
            info = UavClearableBuffer::get_default_init_info(1);
            culler.light_index_counter = UavClearableBuffer{info};
            d3dx::set_name(
                culler.light_index_counter.buffer(), L"Light Index Counter Buffer", core::current_frame_index());
        }
    }
}

auto resize(CullingParameters &culler) -> void
{
    constexpr u32 tile_size{hlsl::LightCullingTileSize};
    // tile_count() rounds up: a view smaller than a tile (a docked panel can be) has one.
    assert(culler.view_width > 0 && culler.view_height > 0);
    const math::u32v2 tile_count{graphics::light::tile_count(culler.view_width, culler.view_height)};

    culler.frustum_count = tile_count.x * tile_count.y;

    // Dispatch parameters for grid frustums
    {
        hlsl::LightCullingDispatchParameters &params{culler.grid_frustums_dispatch_params};
        params.NumThreads = tile_count;
        params.NumThreadGroups.x = static_cast<u32>(math::align_size_up<tile_size>(tile_count.x)) / tile_size;
        params.NumThreadGroups.y = static_cast<u32>(math::align_size_up<tile_size>(tile_count.y)) / tile_size;
    }

    // Dispatch parameters for light culling
    {
        hlsl::LightCullingDispatchParameters &params{culler.light_culling_dispatch_params};
        params.NumThreads.x = tile_count.x * tile_size;
        params.NumThreads.y = tile_count.y * tile_size;
        params.NumThreadGroups = tile_count;
    }

    resize_buffers(culler);
}

auto calculate_grid_frustums(
    const CullingParameters &culler,
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &d3d12_info,
    d3dx::D3D12ResourceBarrier &barriers) -> void
{
    ConstantBuffer &cbuffer{core::cbuffer()};
    hlsl::LightCullingDispatchParameters *const buffer{cbuffer.allocate<hlsl::LightCullingDispatchParameters>()};
    const hlsl::LightCullingDispatchParameters &params{culler.grid_frustums_dispatch_params};
    memcpy(buffer, &params, sizeof(hlsl::LightCullingDispatchParameters));

    // Make frustums buffer writable
    barriers.add(
        culler.frustums.buffer(),
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    barriers.apply(cmd_list);

    using param = LightCullingRootParameter;
    cmd_list->SetComputeRootSignature(light_culling_root_signature);
    cmd_list->SetPipelineState(grid_frustum_pso);
    cmd_list->SetComputeRootConstantBufferView(param::global_shader_data, d3d12_info.global_shader_data);
    cmd_list->SetComputeRootConstantBufferView(param::constants, cbuffer.gpu_address(buffer));
    cmd_list->SetComputeRootUnorderedAccessView(param::frustums_out_or_index_counter, culler.frustums.gpu_address());
    cmd_list->Dispatch(params.NumThreadGroups.x, params.NumThreadGroups.y, 1);

    // Make frustums buffer readable
    // NOTE: cull_lights() will apply this transition.
    barriers.add(
        culler.frustums.buffer(),
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

}

auto initialize() -> bool
{
    return create_root_signatures() && create_psos() && light::initialize();
}

auto shutdown() -> void
{
    light::shutdown();
    assert(light_culling_root_signature && grid_frustum_pso && light_culling_pso);
    core::deferred_release(light_culling_root_signature);
    core::deferred_release(grid_frustum_pso);
    core::deferred_release(light_culling_pso);
}

auto recreate_pipelines() -> bool
{
    ID3D12PipelineState *replacement_grid_pso{nullptr};
    ID3D12PipelineState *replacement_culling_pso{nullptr};
    if (!create_replacement_psos(replacement_grid_pso, replacement_culling_pso))
    {
        core::release(replacement_grid_pso);
        core::release(replacement_culling_pso);
        log::error(log::Category::d3d12, "Failed to rebuild light-culling pipeline state objects");
        return false;
    }

    d3dx::set_name(replacement_grid_pso, L"Reloaded Grid Frustums PSO");
    d3dx::set_name(replacement_culling_pso, L"Reloaded Light Culling PSO");
    core::deferred_release(grid_frustum_pso);
    core::deferred_release(light_culling_pso);
    grid_frustum_pso = replacement_grid_pso;
    light_culling_pso = replacement_culling_pso;
    return true;
}

auto add_culler() -> id::id_type
{
    return light_cullers.add();
}

auto remove_culler(const id::id_type id) -> void
{
    assert(id::is_valid(id));
    light_cullers.remove(id);
}

auto prepare(const D3D12FrameInfo &d3d12_info) -> void
{
    const id::id_type id{d3d12_info.light_culling_id};
    assert(id::is_valid(id) && d3d12_info.camera);
    CullingParameters &culler{light_cullers[id].cullers[d3d12_info.frame_index]};

    if (d3d12_info.surface_width != culler.view_width || d3d12_info.surface_height != culler.view_height)
    {
        culler.view_width = d3d12_info.surface_width;
        culler.view_height = d3d12_info.surface_height;
        resize(culler);
        culler.frustums_changed = true;
    }
    math::m4x4 projection{};
    math::store(projection, d3d12_info.camera->projection());
    using values = std::array<f32, 16>;
    if (std::bit_cast<values>(projection) != std::bit_cast<values>(culler.projection))
    {
        culler.projection = projection;
        culler.frustums_changed = true;
    }
}

auto cull_lights(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12FrameInfo &d3d12_info,
    d3dx::D3D12ResourceBarrier &barriers) -> void
{
    const id::id_type id{d3d12_info.light_culling_id};
    assert(id::is_valid(id));
    CullingParameters &culler{light_cullers[id].cullers[d3d12_info.frame_index]};

    if (culler.frustums_changed)
    {
        calculate_grid_frustums(culler, cmd_list, d3d12_info, barriers);
        culler.frustums_changed = false;
    }

    hlsl::LightCullingDispatchParameters &params{culler.light_culling_dispatch_params};
    params.NumLights = light::cullable_light_count(d3d12_info.info->light_set_key);
    params.DepthBufferSrvIndex = gpass::depth_buffer(d3d12_info).srv().index;

    // NOTE: we update culler.has_lights after this statement, so the light culling shader
    //       will run once to clear the buffers when there're no lights.
    if (!params.NumLights && !culler.has_lights)
    {
        return;
    }

    culler.has_lights = params.NumLights > 0;

    ConstantBuffer &cbuffer{core::cbuffer()};
    hlsl::LightCullingDispatchParameters *const buffer{cbuffer.allocate<hlsl::LightCullingDispatchParameters>()};
    memcpy(buffer, &params, sizeof(hlsl::LightCullingDispatchParameters));

    // Make light grid and light index buffers writable
    barriers.add(
        culler.light_grid_and_index_list.buffer(),
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    barriers.apply(cmd_list);

    constexpr math::u32v4 clear_value{.x = 0, .y = 0, .z = 0, .w = 0};
    culler.light_index_counter.clear_uav(cmd_list, &clear_value.x);

    cmd_list->SetComputeRootSignature(light_culling_root_signature);
    cmd_list->SetPipelineState(light_culling_pso);
    using param = LightCullingRootParameter;
    cmd_list->SetComputeRootConstantBufferView(param::global_shader_data, d3d12_info.global_shader_data);
    cmd_list->SetComputeRootConstantBufferView(param::constants, cbuffer.gpu_address(buffer));
    cmd_list->SetComputeRootUnorderedAccessView(
        param::frustums_out_or_index_counter, culler.light_index_counter.gpu_address());
    cmd_list->SetComputeRootShaderResourceView(param::frustums_in, culler.frustums.gpu_address());
    cmd_list->SetComputeRootShaderResourceView(param::culling_info, light::culling_info_buffer(d3d12_info.frame_index));
    cmd_list->SetComputeRootShaderResourceView(
        param::bounding_spheres, light::bounding_spheres_buffer(d3d12_info.frame_index));
    cmd_list->SetComputeRootUnorderedAccessView(
        param::light_grid_opaque, culler.light_grid_and_index_list.gpu_address());
    cmd_list->SetComputeRootUnorderedAccessView(param::light_index_list_opaque, culler.light_index_list_opaque_buffer);

    cmd_list->Dispatch(params.NumThreadGroups.x, params.NumThreadGroups.y, 1);

    // Make light grid and light index buffers readable
    // NOTE: this transition barrier will be applied by the caller of this function.
    barriers.add(
        culler.light_grid_and_index_list.buffer(),
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

auto light_grid_opaque(const id::id_type light_culling_id, const u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS
{
    assert(frame_index < frame_buffer_count && id::is_valid(light_culling_id));
    return light_cullers[light_culling_id].cullers[frame_index].light_grid_and_index_list.gpu_address();
}

auto light_index_list_opaque(const id::id_type light_culling_id, const u32 frame_index) -> D3D12_GPU_VIRTUAL_ADDRESS
{
    assert(frame_index < frame_buffer_count && id::is_valid(light_culling_id));
    return light_cullers[light_culling_id].cullers[frame_index].light_index_list_opaque_buffer;
}

}
