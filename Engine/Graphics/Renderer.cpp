// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Renderer.h"

#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "Graphics/FrameTimings.h"
#include "GraphicsPlatformInterface.h"
#include "Scene.h"
#if PRIMAL_GRAPHICS_D3D12
#include "Direct3D12/D3D12Interface.h"
#endif
#if PRIMAL_GRAPHICS_VULKAN
#include "Vulkan/VulkanInterface.h"
#endif

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iterator>
#include <string_view>
#include <utility>

namespace primal::graphics
{
namespace
{

// Defines where the compiled engine shaders file is located for each one of the supported APIs.
constexpr const char *engine_shader_paths[]{
    "./shaders/d3d12/shaders.bin",
    "./shaders/vulkan/shaders.bin",
};
static_assert(std::size(engine_shader_paths) == std::to_underlying(GraphicsPlatform::count));

PlatformInterface gfx{};

// The frames of the caller's frame, with their frame infos filled in. Kept between frames (no allocation).
utl::vector<SurfaceFrame> filled_frames;

// The validation counters of the running backend's validation layer. Atomic: the layer calls the backend's callback
// from whichever thread made the Vulkan call.
std::atomic<u32> validation_error_count{0};
std::atomic<u32> validation_warning_count{0};
bool validation_is_enabled{false};

// The frame's phases, summed over the frames since the last frame_timings() call. The frame thread writes them and
// reads them, so no lock is needed.
struct TimingAccumulator
{
    f32 scene_prepare_ms{0.f};
    f32 collect_ms{0.f};
    f32 jobs_ms{0.f};
    f32 record_ms{0.f};
    f32 submit_ms{0.f};
    f32 total_ms{0.f};
    u32 frames{0};
    u32 render_items{0};
};

TimingAccumulator timings{};

auto add_content_material(const void *const data) -> id::id_type
{
    assert(data);
    return add_material(*static_cast<const MaterialInitInfo *>(data));
}

#ifndef PRIMAL_PLUS
// D3D12 fills this interface on Windows; that code is compiled out in the Linux CMake build.
// NOLINTNEXTLINE(misc-const-correctness)
auto select_platform_interface(const GraphicsPlatform platform, [[maybe_unused]] PlatformInterface &pi) -> bool
{
    switch (platform)
    {
#if PRIMAL_GRAPHICS_D3D12
        case GraphicsPlatform::direct3d12: d3d12::get_platform_interface(pi); break;
#endif
#if PRIMAL_GRAPHICS_VULKAN
        case GraphicsPlatform::vulkan: vulkan::get_platform_interface(pi); break;
#endif
        default: log::error(log::Category::graphics, "There is no graphics backend for this platform"); return false;
    }

    assert(pi.platform == platform);
    return true;
}
#endif
}

#ifdef PRIMAL_PLUS
extern auto set_platform_interface(GraphicsPlatform platform, PlatformInterface &pi) -> bool;

auto select_platform_interface(const GraphicsPlatform platform, PlatformInterface &pi) -> bool
{
    return set_platform_interface(platform, pi);
}
#endif

// Installs a backend's interface (a test's fake one).
auto set_platform_interface(const PlatformInterface &backend) -> bool
{
    gfx = backend;
    return true;
}

auto initialize(const GraphicsPlatform platform) -> bool
{
    gfx.reload_shaders = nullptr;
    // The backend's validation counters start again with the backend. The backend says afterwards whether its
    // validation layer is on.
    reset_validation_stats(false);
    if (!select_platform_interface(platform, gfx) || !gfx.initialize())
    {
        gfx.reload_shaders = nullptr;
        gfx.platform = static_cast<GraphicsPlatform>(-1);
        return false;
    }

    primal::content::set_resource_backend({
        .add_mesh = add_mesh,
        .remove_mesh = remove_mesh,
        .add_material = add_content_material,
        .remove_material = remove_material,
        .add_texture = add_texture,
        .remove_texture = remove_texture,
    });
    return true;
}

auto shutdown() -> void
{
    if (gfx.platform != static_cast<GraphicsPlatform>(-1))
    {
        // The scene's render items go before the content they use.
        scene::release();
        gfx.shutdown();
        gfx.reload_shaders = nullptr;
        gfx.platform = static_cast<GraphicsPlatform>(-1);
    }
}

auto reload_shaders() -> ShaderReloadResult
{
    if (!gfx.reload_shaders)
    {
        return ShaderReloadResult::unavailable;
    }
    return gfx.reload_shaders() ? ShaderReloadResult::succeeded : ShaderReloadResult::failed;
}

auto validation_stats() -> ValidationStats
{
    return ValidationStats{
        .is_enabled = validation_is_enabled,
        .error_count = validation_error_count.load(),
        .warning_count = validation_warning_count.load(),
    };
}

auto report_validation_message(const bool is_error) -> void
{
    if (is_error)
    {
        ++validation_error_count;
    }
    else
    {
        ++validation_warning_count;
    }
}

auto reset_validation_stats(const bool is_enabled) -> void
{
    validation_error_count = 0;
    validation_warning_count = 0;
    validation_is_enabled = is_enabled;
}

auto report_frame_timings(
    const f32 collect_ms,
    const f32 jobs_ms,
    const f32 record_ms,
    const f32 submit_ms,
    const u32 render_items) -> void
{
    timings.collect_ms += collect_ms;
    timings.jobs_ms += jobs_ms;
    timings.record_ms += record_ms;
    timings.submit_ms += submit_ms;
    timings.render_items = render_items;
}

auto report_scene_prepare(const f32 ms) -> void
{
    timings.scene_prepare_ms += ms;
}

auto frame_timings() -> FrameTimings
{
    FrameTimings result{};
    const u32 frames{timings.frames};
    if (frames)
    {
        const f32 count{static_cast<f32>(frames)};
        result = {
            .scene_prepare_ms = timings.scene_prepare_ms / count,
            .collect_ms = timings.collect_ms / count,
            .jobs_ms = timings.jobs_ms / count,
            .record_ms = timings.record_ms / count,
            .submit_ms = timings.submit_ms / count,
            .total_ms = timings.total_ms / count,
            .frames = frames,
            .render_items = timings.render_items,
        };
    }
    timings = {};
    return result;
}

auto set_option(const RendererOption option, const void *const parameter, const u32 parameter_size) -> void
{
    gfx.set_option(option, parameter, parameter_size);
}

auto env_flag(const char *const name, const bool fallback) -> bool
{
#ifdef _MSC_VER
    // std::getenv is deprecated by MSVC (C4996).
    char *env{nullptr};
    size_t size{0};
    if (_dupenv_s(&env, &size, name) != 0 || !env)
    {
        return fallback;
    }
    const bool enabled{std::string_view{env} != "0"};
    std::free(env);
    return enabled;
#else
    const char *const env{std::getenv(name)};
    if (!env)
    {
        return fallback;
    }
    return std::string_view{env} != "0";
#endif
}

auto get_option(const RendererOption option, void *const parameter, const u32 parameter_size) -> void
{
    gfx.get_option(option, parameter, parameter_size);
}

auto get_engine_shaders_path() -> const char *
{
    return engine_shader_paths[std::to_underlying(gfx.platform)];
}

auto get_engine_shaders_path(const GraphicsPlatform platform) -> const char *
{
    return engine_shader_paths[std::to_underlying(platform)];
}

auto create_surface(const platform::Window window) -> Surface
{
    return gfx.surface.create(window);
}

auto create_offscreen_surface(const u32 width, const u32 height) -> Surface
{
    return gfx.surface.create_offscreen(width, height);
}

auto is_offscreen_surface(const SurfaceId id) -> bool
{
    return gfx.surface.is_offscreen(id);
}

auto request_readback(const SurfaceId id, readback_callback callback) -> bool
{
    if (!gfx.request_readback)
    {
        return false; // no backend yet
    }
    return gfx.request_readback(id, std::move(callback));
}

auto request_pick(const SurfaceId id, const u32 x, const u32 y, pick_callback callback) -> bool
{
    if (!gfx.request_pick)
    {
        return false; // no backend yet
    }
    return gfx.request_pick(id, x, y, std::move(callback));
}

auto remove_surface(const SurfaceId id) -> void
{
    assert(id::is_valid(id));
    gfx.surface.remove(id);
}

auto render_frame(const std::span<const SurfaceFrame> frames) -> void
{
    assert(gfx.render_frame);
    const frame_clock::time_point start{frame_clock::now()};
    // The frame infos are filled in place, so the caller's frames are copied into the shared layer's own.
    filled_frames.clear();
    for (const SurfaceFrame &frame : frames)
    {
        assert(frame.surface.is_valid());
        filled_frames.emplace_back(frame);
    }
    for (u32 i{0}; i < static_cast<u32>(filled_frames.size()); ++i)
    {
        if (filled_frames[i].info.render_item_ids == nullptr)
        {
            // The scene fills in the render items and their LOD thresholds for this surface.
            scene::fill_frame_info(filled_frames[i].info, i);
        }
    }
    gfx.render_frame(std::span<const SurfaceFrame>{filled_frames.data(), filled_frames.size()});
    timings.total_ms += ms_since(start);
    ++timings.frames;
}

auto Surface::resize(const u32 width, const u32 height) const -> void
{
    assert(is_valid());
    gfx.surface.resize(_id, width, height);
}

auto Surface::width() const -> u32
{
    assert(is_valid());
    return gfx.surface.width(_id);
}

auto Surface::height() const -> u32
{
    assert(is_valid());
    return gfx.surface.height(_id);
}

auto add_mesh(const u8 *const data, id::id_type *const ids, const u32 count) -> void
{
    gfx.resources.add_mesh(data, ids, count);
}

auto remove_mesh(const id::id_type *const ids, const u32 count) -> void
{
    gfx.resources.remove_mesh(ids, count);
}

auto add_texture(const u8 *const data) -> id::id_type
{
    return gfx.resources.add_texture(data);
}

auto remove_texture(const id::id_type id) -> void
{
    gfx.resources.remove_texture(id);
}

auto add_material(const MaterialInitInfo info) -> id::id_type
{
    return gfx.resources.add_material(info);
}

auto remove_material(const id::id_type id) -> void
{
    gfx.resources.remove_material(id);
}

auto add_render_item(
    const id::id_type entity_id,
    const id::id_type geometry_content_id,
    const u32 material_count,
    const id::id_type *const material_ids) -> id::id_type
{
    if (gfx.resources.add_render_item == nullptr)
    {
        return id::invalid_id; // no backend yet
    }
    return gfx.resources.add_render_item(entity_id, geometry_content_id, material_count, material_ids);
}

auto remove_render_item(const id::id_type id) -> void
{
    if (gfx.resources.remove_render_item == nullptr)
    {
        return; // no backend yet
    }
    gfx.resources.remove_render_item(id);
}
}
