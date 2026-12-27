// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Graphics/Picking.h"
#include "Graphics/Readback.h"
#include "Graphics/UiDrawData.h"
#include "Platform/Window.h"
#include "Utilities/MathTypes.h"

#include <span>

namespace primal::graphics
{

enum class RendererOption : u64
{
    vsync,
    raytracing,
    msaa,

    count
};

// What the running backend's validation layer reported. The counters are reset when the backend starts and stay
// readable after it stops, so a test can check them at the end of its run.
struct ValidationStats
{
    bool is_enabled{false};
    u32 error_count{0};
    u32 warning_count{0};
};

// One surface's view in a frame. The caller sets the light set, the camera and the frame times; the render items and
// their LOD thresholds are filled in from the scene (graphics::scene::prepare(), Graphics/Scene.h) when the caller
// leaves render_item_ids null.
struct FrameInfo
{
    id::id_type *render_item_ids{nullptr};
    f32 *thresholds{nullptr};
    u64 light_set_key{0};
    f32 last_frame_time{16.7f};
    f32 average_frame_time{16.7f};
    u32 render_item_count{0};
    // The entity (game_entity::EntityId) whose render::Camera the surface renders from; an invalid id draws nothing.
    id::id_type camera_entity{id::invalid_id};
};

DEFINE_TYPED_ID(SurfaceId);

class Surface
{
  public:
    constexpr explicit Surface(SurfaceId id)
        : _id{id}
    {
    }
    constexpr Surface() = default;
    constexpr auto get_id() const -> SurfaceId
    {
        return _id;
    }
    constexpr auto is_valid() const -> bool
    {
        return id::is_valid(_id);
    }

    PRIMAL_API auto resize(u32 width, u32 height) const -> void;
    PRIMAL_API auto width() const -> u32;
    PRIMAL_API auto height() const -> u32;

  private:
    SurfaceId _id{id::invalid_id};
};

// One surface of a frame and what it shows (render_frame()).
struct SurfaceFrame
{
    Surface surface;
    FrameInfo info;
    // The UI drawn over the surface after the post-processing (null: no UI). The data must stay valid until
    // render_frame() returns, which copies it.
    const UiDrawData *ui{nullptr};
    // Drawn after the post-processing, below the UI.
    Outline outline{};
};

struct RenderSurface
{
    platform::Window window;
    primal::graphics::Surface surface;
};

struct ShaderFlags
{
    enum Flags : u32
    {
        none = 0x0,
        vertex = 0x01,
        hull = 0x02,
        domain = 0x04,
        geometry = 0x08,
        pixel = 0x10,
        compute = 0x20,
        amplification = 0x40,
        mesh = 0x80,
    };
};

struct ShaderType
{
    enum Type : u32
    {
        vertex = 0,
        hull,
        domain,
        geometry,
        pixel,
        compute,
        amplification,
        mesh,

        count
    };
};

struct MaterialType
{
    enum Type : u32
    {
        opaque,
        // transparent, unlit, clear_coat, cloth, skin, foliage, hair, etc.

        count
    };
};

struct MaterialSurface
{
    u8 base_color[4]{255, 255, 255, 255};
    u8 emissive[3]{0, 0, 0};
    u8 metallic{0};
    u8 roughness{225};
    u8 input_mask{0}; // A set bit means to use a texture for the corresponding surface property
    u16 emissive_intensity{0};
};

struct MaterialInitInfo
{
    id::id_type *texture_ids;
    MaterialSurface surface;
    MaterialType::Type type;
    u32 texture_count; // NOTE: textures are optional, so, texture count may be 0 and texture_ids may be nullptr.
    id::id_type shader_ids[ShaderType::count]{
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id};
};

struct PrimitiveTopology
{
    enum Type : u32
    {
        point_list = 1,
        line_list,
        line_strip,
        triangle_list,
        triangle_strip,

        count
    };
};

#ifndef PRIMAL_PLUS
enum class GraphicsPlatform : u32
{
    direct3d12 = 0,
    vulkan,

    count
};
#else
#include "Graphics/GraphicsPlatform.h"
#endif

enum class ShaderReloadResult : u8
{
    unavailable,
    succeeded,
    failed,
};

PRIMAL_API auto initialize(GraphicsPlatform platform) -> bool;
PRIMAL_API auto shutdown() -> void;
[[nodiscard]] PRIMAL_API auto reload_shaders() -> ShaderReloadResult;

// The validation messages the running backend's validation layer reported.
[[nodiscard]] PRIMAL_API auto validation_stats() -> ValidationStats;
// A backend's validation layer reports a message here. The counters belong to the running backend.
PRIMAL_API auto report_validation_message(bool is_error) -> void;
// A backend starts: the counters start again, and the shared module knows whether its validation layer is on.
PRIMAL_API auto reset_validation_stats(bool is_enabled) -> void;

// The backend's interface (Graphics/GraphicsPlatformInterface.h). The engine picks the backend of the platform; a
// test installs a fake one.
struct PlatformInterface;
PRIMAL_API auto set_platform_interface(const PlatformInterface &backend) -> bool;

PRIMAL_API auto set_option(RendererOption option, const void *const parameter, u32 parameter_size) -> void;
PRIMAL_API auto get_option(RendererOption option, void *const parameter, u32 parameter_size) -> void;

// An environment variable's flag: on unless the value is "0". The backends' switches use it.
[[nodiscard]] auto env_flag(const char *const name, const bool fallback) -> bool;

// Get the location of compiled engine shaders relative to the executable's path.
// The path is for the graphics API that's currently in use.
PRIMAL_API auto get_engine_shaders_path() -> const char *;

// Get the location of compiled engine shaders, for the specified platform, relative to the executable's path.
// The path is for the graphics API that's currently in use.
PRIMAL_API auto get_engine_shaders_path(GraphicsPlatform platform) -> const char *;

PRIMAL_API auto create_surface(platform::Window window) -> Surface;
// A surface without a window (the editor's viewports): it renders like a window's, into its own RGBA16F texture,
// which another surface's UI shows with UiDrawCommand::surface_id.
PRIMAL_API auto create_offscreen_surface(u32 width, u32 height) -> Surface;
PRIMAL_API auto is_offscreen_surface(SurfaceId id) -> bool;
PRIMAL_API auto remove_surface(SurfaceId id) -> void;
// Copies the offscreen surface's picture after the next render_frame() that renders it, and calls `callback` with it
// at the end of a later render_frame() (at most frame_buffer_count frames later; the callback may request readbacks
// and remove or resize surfaces). Removing the surface first drops the request without calling it. False: `id` isn't
// an offscreen surface.
[[nodiscard]] PRIMAL_API auto request_readback(SurfaceId id, readback_callback callback) -> bool;
// Finds the mesh under a pixel of the surface (from the top left). The next render_frame() that renders the surface
// draws its meshes once more into that pixel, and `callback` gets the answer as request_readback()'s does. Removing the
// surface first drops the request without calling it. False: there is no such surface.
[[nodiscard]] PRIMAL_API auto request_pick(SurfaceId id, u32 x, u32 y, pick_callback callback) -> bool;
// Renders one frame on every surface of `frames`: one wait for the GPU, one submission and one present for all of
// them. The frame info of each surface is filled in from the scene (the render items and their LOD thresholds) when
// the caller leaves its render items null. Call graphics::scene::prepare() before it, on the same thread.
PRIMAL_API auto render_frame(std::span<const SurfaceFrame> frames) -> void;

PRIMAL_API auto add_mesh(const u8 *const data, id::id_type *const ids, u32 count) -> void;
PRIMAL_API auto remove_mesh(const id::id_type *const ids, u32 count) -> void;

PRIMAL_API auto add_texture(const u8 *const data) -> id::id_type;
PRIMAL_API auto remove_texture(id::id_type id) -> void;

PRIMAL_API auto add_material(MaterialInitInfo info) -> id::id_type;
PRIMAL_API auto remove_material(id::id_type id) -> void;

auto add_render_item(
    id::id_type entity_id,
    id::id_type geometry_content_id,
    u32 material_count,
    const id::id_type *const material_ids) -> id::id_type;
auto remove_render_item(id::id_type id) -> void;
}
