// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Renderer.h"

#include <span>

namespace primal::graphics
{
struct PlatformInterface
{
    auto (*initialize)() -> bool;
    auto (*shutdown)() -> void;
    auto (*reload_shaders)() -> bool;

    // One frame on every surface of the span: one wait for the GPU, one submission and one present for all of them.
    auto (*render_frame)(std::span<const SurfaceFrame>) -> void;

    auto (*set_option)(RendererOption, const void *const, u32) -> void;
    auto (*get_option)(RendererOption, void *const, u32) -> void;

    struct
    {
        auto (*create)(platform::Window) -> graphics::Surface;
        auto (*create_offscreen)(u32, u32) -> graphics::Surface;
        auto (*is_offscreen)(SurfaceId) -> bool;
        auto (*remove)(SurfaceId) -> void;
        auto (*resize)(SurfaceId, u32, u32) -> void;
        auto (*width)(SurfaceId) -> u32;
        auto (*height)(SurfaceId) -> u32;
    } surface;

    // The offscreen surface's picture, copied back after the UI pass and handed to the callback at the end of a later
    // render_frame().
    auto (*request_readback)(SurfaceId, readback_callback) -> bool;
    // The entity of the mesh under a pixel, with the same timing.
    auto (*request_pick)(SurfaceId, u32, u32, pick_callback) -> bool;

    struct
    {
        auto (*add_mesh)(const u8 *const, id::id_type *const, u32) -> void;
        auto (*remove_mesh)(const id::id_type *const, u32) -> void;
        auto (*add_texture)(const u8 *const) -> id::id_type;
        auto (*remove_texture)(id::id_type) -> void;
        auto (*add_material)(MaterialInitInfo) -> id::id_type;
        auto (*remove_material)(id::id_type) -> void;
        auto (*add_render_item)(id::id_type, id::id_type, u32, const id::id_type *const) -> id::id_type;
        auto (*remove_render_item)(id::id_type) -> void;
    } resources;

    GraphicsPlatform platform = static_cast<GraphicsPlatform>(-1);
};
}
