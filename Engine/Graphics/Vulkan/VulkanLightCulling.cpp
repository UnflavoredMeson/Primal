// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Port of Direct3D12/D3D12LightCulling.cpp (Copyright (c) Arash Khatami): the Vulkan counterpart of the tiled light
// culling.
#include "VulkanLightCulling.h"

#include "Graphics/Camera.h"
#include "Graphics/Lights.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "Utilities/FreeList.h"
#include "Utilities/Math.h"
#include "VulkanCore.h"
#include "VulkanGPass.h"
#include "VulkanLight.h"
#include "VulkanResources.h"
#include "VulkanShaders.h"

#include <array>
#include <bit>
#include <cstring>
#include <iterator>

namespace primal::graphics::vulkan::delight
{
namespace
{

// Registers of the light culling root parameters (GridFrustums.hlsl, CullLights.hlsl); the same root signature for
// both shaders, like d3d12's light_culling_root_parameter.
struct LightCullingRegister
{
    enum : u32
    {
        global_shader_data = 0,            // b0
        constants = 1,                     // b1
        frustums_out_or_index_counter = 0, // u0
        frustums_in = 0,                   // t0
        culling_info = 1,                  // t1
        bounding_spheres = 2,              // t2
        light_grid_opaque = 1,             // u1
        light_index_list_opaque = 3,       // u3
    };
};

// The culling's buffers are storage buffers: the compute shader writes them, the gpass's pixel shader reads the light
// grid and the index list.
constexpr vkx::ResourceState compute_write{
    .stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
    .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr vkx::ResourceState shader_read{
    .stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
// Before overwriting a buffer that was only read: a write after a read only needs an execution dependency.
constexpr vkx::ResourceState after_shader_read{
    .stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    .access = VK_ACCESS_2_NONE};

struct CullingParameters
{
    VulkanBuffer frustums;
    VulkanBuffer light_grid_and_index_list;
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
    vkx::BufferRange light_grid_opaque_buffer{};
    vkx::BufferRange light_index_list_opaque_buffer{};
    // NOTE: initialize has_lights with 'true' so that the culling shader
    //       is run at least once in order to clear the buffer.
    bool has_lights{true};
};

struct LightCuller
{
    CullingParameters cullers[frame_buffer_count]{};
};

vkx::RootSignature light_culling_root_signature{};
VkPipeline grid_frustum_pso{VK_NULL_HANDLE};
VkPipeline light_culling_pso{VK_NULL_HANDLE};
utl::free_list<LightCuller> light_cullers;

auto create_root_signature() -> bool
{
    assert(!light_culling_root_signature.is_valid());
    using parameter = vkx::RootParameter;
    using reg = LightCullingRegister;
    constexpr VkShaderStageFlags compute{VK_SHADER_STAGE_COMPUTE_BIT};
    const parameter parameters[]{
        parameter::cbv(reg::global_shader_data, compute),
        parameter::cbv(reg::constants, compute),
        parameter::uav(reg::frustums_out_or_index_counter, compute),
        parameter::srv(reg::frustums_in, compute),
        parameter::srv(reg::culling_info, compute),
        parameter::srv(reg::bounding_spheres, compute),
        parameter::uav(reg::light_grid_opaque, compute),
        parameter::uav(reg::light_index_list_opaque, compute),
    };

    light_culling_root_signature = vkx::create_root_signature(
        &parameters[0], static_cast<u32>(std::size(parameters)), "Light Culling Root Signature");
    return light_culling_root_signature.is_valid();
}

auto create_pipelines() -> bool
{
    assert(!grid_frustum_pso && !light_culling_pso);
    grid_frustum_pso = vkx::create_compute_pipeline(
        light_culling_root_signature.layout,
        shaders::get_engine_shader(shaders::EngineShader::grid_frustums_cs),
        "Grid Frustums Pipeline");
    light_culling_pso = vkx::create_compute_pipeline(
        light_culling_root_signature.layout,
        shaders::get_engine_shader(shaders::EngineShader::light_culling_cs),
        "Light Culling Pipeline");
    return grid_frustum_pso && light_culling_pso;
}

auto resize_buffers(CullingParameters &culler) -> void
{
    const math::u32v2 tiles{graphics::light::tile_count(culler.view_width, culler.view_height)};
    const u32 frustum_count{tiles.x * tiles.y};

    // The light index list follows the light grid in the same buffer. D3D12 puts it at a 16-byte offset; here the
    // offset must also be a multiple of the storage buffer offset alignment (it's bound as a root descriptor).
    const u32 alignment{core::storage_buffer_offset_alignment()};
    const u32 frustums_buffer_size{static_cast<u32>(sizeof(hlsl::Frustum)) * frustum_count};
    const u32 light_grid_buffer_size{
        static_cast<u32>(math::align_size_up(graphics::light::light_grid_bytes(tiles), alignment))};
    const u32 light_index_list_buffer_size{graphics::light::index_list_bytes(tiles)};
    const u32 light_grid_and_index_list_buffer_size{light_grid_buffer_size + light_index_list_buffer_size};

    VulkanBufferInitInfo info{};
    info.alignment = sizeof(math::v4);
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

    if (frustums_buffer_size > culler.frustums.size())
    {
        info.size = frustums_buffer_size;
        culler.frustums = VulkanBuffer{info, false};
        vkx::set_name(culler.frustums.buffer(), "Light Grid Frustums Buffer", frustum_count);
    }

    if (light_grid_and_index_list_buffer_size > culler.light_grid_and_index_list.size())
    {
        info.size = light_grid_and_index_list_buffer_size;
        culler.light_grid_and_index_list = VulkanBuffer{info, false};
        // The culling shader clears it. Without lights to cull it wouldn't run, and the pixel shaders would read lights
        // from anywhere.
        culler.has_lights = true;
        vkx::set_name(
            culler.light_grid_and_index_list.buffer(),
            "Light Grid and Index List Buffer",
            light_grid_and_index_list_buffer_size);

        if (!culler.light_index_counter.buffer())
        {
            // The counter the culling shader adds the tiles' light counts to. It is cleared with a fill, so it needs
            // the transfer usage too.
            VulkanBufferInitInfo counter_info{};
            counter_info.size = sizeof(u32);
            counter_info.alignment = sizeof(math::v4);
            counter_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            culler.light_index_counter = UavClearableBuffer{counter_info};
        }
    }

    // NOTE: D3D12 binds the whole buffer from the start (or the index list's start) as root views; root views have
    //       no size. Vulkan ranges do, so the light grid range is limited to the current view's tiles.
    culler.light_grid_opaque_buffer = culler.light_grid_and_index_list.range(0, light_grid_buffer_size);
    culler.light_index_list_opaque_buffer =
        culler.light_grid_and_index_list.range(light_grid_buffer_size, light_index_list_buffer_size);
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
    const VkCommandBuffer cmd,
    const VulkanFrameInfo &vulkan_info,
    vkx::VulkanBarrier &barriers) -> void
{
    ConstantBuffer &cbuffer{core::cbuffer()};
    hlsl::LightCullingDispatchParameters *const buffer{cbuffer.allocate<hlsl::LightCullingDispatchParameters>()};
    if (!buffer)
    {
        return;
    }
    const hlsl::LightCullingDispatchParameters &params{culler.grid_frustums_dispatch_params};
    std::memcpy(buffer, &params, sizeof(hlsl::LightCullingDispatchParameters));

    // Make the frustums buffer writable. The buffer was read by the culling shader of the last frame: a write after a
    // read only needs an execution dependency.
    // NOTE: this also applies the barriers the caller added (gpass: depth buffer -> depth_read, which this pass
    //       samples).
    barriers.add(culler.frustums.buffer(), after_shader_read, compute_write);
    barriers.apply(cmd);

    using reg = LightCullingRegister;
    ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, grid_frustum_pso);
    vkx::RootDescriptors root{};
    root.cbv(reg::global_shader_data, vulkan_info.global_shader_data);
    root.cbv(reg::constants, cbuffer.range(buffer));
    root.uav(reg::frustums_out_or_index_counter, culler.frustums.range());
    root.push(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, light_culling_root_signature);
    ::vkCmdDispatch(cmd, params.NumThreadGroups.x, params.NumThreadGroups.y, 1);

    // Make the frustums buffer readable.
    // NOTE: cull_lights() will apply this transition.
    barriers.add(culler.frustums.buffer(), compute_write, shader_read);
}

[[nodiscard]] auto culler_of(const VulkanFrameInfo &vulkan_info) -> CullingParameters *
{
    const id::id_type id{vulkan_info.light_culling_id};
    if (!id::is_valid(id) || vulkan_info.frame_index >= frame_buffer_count)
    {
        return nullptr;
    }
    return &light_cullers[id].cullers[vulkan_info.frame_index];
}

}

auto initialize() -> bool
{
    // NOTE: the shared light module (light::initialize) is the core's business: it is initialized before this module.
    return create_root_signature() && create_pipelines();
}

auto recreate_pipelines() -> bool
{
    VkPipeline replacement_grid{VK_NULL_HANDLE};
    VkPipeline replacement_culling{VK_NULL_HANDLE};
    replacement_grid = vkx::create_compute_pipeline(
        light_culling_root_signature.layout,
        shaders::get_engine_shader(shaders::EngineShader::grid_frustums_cs),
        "Reloaded Grid Frustums Pipeline");
    replacement_culling = vkx::create_compute_pipeline(
        light_culling_root_signature.layout,
        shaders::get_engine_shader(shaders::EngineShader::light_culling_cs),
        "Reloaded Light Culling Pipeline");
    if (!replacement_grid || !replacement_culling)
    {
        core::deferred_release(replacement_grid);
        core::deferred_release(replacement_culling);
        log::error(log::Category::vulkan, "The light culling pipelines could not be made again.");
        return false;
    }

    core::deferred_release(grid_frustum_pso);
    core::deferred_release(light_culling_pso);
    grid_frustum_pso = replacement_grid;
    light_culling_pso = replacement_culling;
    return true;
}

auto shutdown() -> void
{
    vkx::release(light_culling_root_signature);
    light_culling_root_signature = {};
    // The pipelines go with the deferred release; the handles are cleared, so a backend that starts again makes them
    // again.
    core::deferred_release(grid_frustum_pso);
    core::deferred_release(light_culling_pso);
    grid_frustum_pso = VK_NULL_HANDLE;
    light_culling_pso = VK_NULL_HANDLE;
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

auto prepare(const VulkanFrameInfo &vulkan_info) -> void
{
    CullingParameters *const culler{culler_of(vulkan_info)};
    if (!culler || !vulkan_info.camera)
    {
        return;
    }

    if (vulkan_info.surface_width != culler->view_width || vulkan_info.surface_height != culler->view_height)
    {
        culler->view_width = vulkan_info.surface_width;
        culler->view_height = vulkan_info.surface_height;
        resize(*culler);
        culler->frustums_changed = true;
    }
    math::m4x4 projection{};
    math::store(projection, vulkan_info.camera->projection());
    using values = std::array<f32, 16>;
    if (std::bit_cast<values>(projection) != std::bit_cast<values>(culler->projection))
    {
        culler->projection = projection;
        culler->frustums_changed = true;
    }
}

auto cull_lights(const VkCommandBuffer cmd, const VulkanFrameInfo &vulkan_info, vkx::VulkanBarrier &barriers) -> void
{
    CullingParameters *const culler{culler_of(vulkan_info)};
    if (!culler || !vulkan_info.info)
    {
        return;
    }
    // The culling's buffers are made by prepare(); without them there is nothing to cull into.
    if (!culler->light_grid_opaque_buffer.is_valid())
    {
        return;
    }

    if (culler->frustums_changed)
    {
        calculate_grid_frustums(*culler, cmd, vulkan_info, barriers);
        culler->frustums_changed = false;
    }

    hlsl::LightCullingDispatchParameters &params{culler->light_culling_dispatch_params};
    params.NumLights = light::cullable_light_count(vulkan_info.info->light_set_key);
    params.DepthBufferSrvIndex = gpass::depth_buffer(vulkan_info).srv().index;

    // NOTE: we update culler.has_lights after this statement, so the light culling shader
    //       will run once to clear the buffers when there're no lights.
    if (!params.NumLights && !culler->has_lights)
    {
        return;
    }

    culler->has_lights = params.NumLights > 0;

    ConstantBuffer &cbuffer{core::cbuffer()};
    hlsl::LightCullingDispatchParameters *const buffer{cbuffer.allocate<hlsl::LightCullingDispatchParameters>()};
    if (!buffer)
    {
        return;
    }
    std::memcpy(buffer, &params, sizeof(hlsl::LightCullingDispatchParameters));

    // Make the light grid and the light index buffers writable, and the index counter clearable.
    // NOTE: this also applies the barriers the caller added (gpass: depth buffer -> depth_read, which this pass
    //       samples).
    barriers.add(culler->light_grid_and_index_list.buffer(), after_shader_read, compute_write);
    barriers.add(culler->light_index_counter.buffer(), compute_write, vkx::resource_states.copy_dest);
    barriers.apply(cmd);

    constexpr math::u32v4 clear_value{.x = 0, .y = 0, .z = 0, .w = 0};
    culler->light_index_counter.clear_uav(cmd, &clear_value.x);
    // D3D12's ClearUnorderedAccessViewUint needs no barrier before the dispatch in the same state; a fill (transfer)
    // does.
    barriers.add(culler->light_index_counter.buffer(), vkx::resource_states.copy_dest, compute_write);
    barriers.apply(cmd);

    using reg = LightCullingRegister;
    ::vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, light_culling_pso);
    vkx::RootDescriptors root{};
    root.cbv(reg::global_shader_data, vulkan_info.global_shader_data);
    root.cbv(reg::constants, cbuffer.range(buffer));
    root.uav(reg::frustums_out_or_index_counter, culler->light_index_counter.range());
    root.srv(reg::frustums_in, culler->frustums.range());
    root.srv(reg::culling_info, light::culling_info_buffer(vulkan_info));
    root.srv(reg::bounding_spheres, light::bounding_spheres_buffer(vulkan_info));
    root.uav(reg::light_grid_opaque, culler->light_grid_opaque_buffer);
    root.uav(reg::light_index_list_opaque, culler->light_index_list_opaque_buffer);
    root.push(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, light_culling_root_signature);
    // The shader reads the depth buffer from the resource heap.
    vkx::bind_resource_heap(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, light_culling_root_signature);

    ::vkCmdDispatch(cmd, params.NumThreadGroups.x, params.NumThreadGroups.y, 1);

    // Make the light grid and the light index buffers readable.
    // NOTE: this transition barrier will be applied by the caller of this function.
    barriers.add(culler->light_grid_and_index_list.buffer(), compute_write, shader_read);
}

auto light_grid_opaque(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange
{
    const CullingParameters *const culler{culler_of(vulkan_info)};
    return culler ? culler->light_grid_opaque_buffer : vkx::BufferRange{};
}

auto light_index_list_opaque(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange
{
    const CullingParameters *const culler{culler_of(vulkan_info)};
    return culler ? culler->light_index_list_opaque_buffer : vkx::BufferRange{};
}

}
