// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Renderer.h"

namespace primal::graphics
{
struct PlatformInterface
{
    auto (*initialize)() -> bool;
    auto (*shutdown)() -> void;
    auto (*reload_shaders)() -> bool;

    auto (*set_option)(RendererOption, const void *const, u32) -> void;
    auto (*get_option)(RendererOption, void *const, u32) -> void;
    auto (*validation_stats)() -> ValidationStats;

    struct
    {
        auto (*create)(platform::Window) -> graphics::Surface;
        auto (*remove)(SurfaceId) -> void;
        auto (*resize)(SurfaceId, u32, u32) -> void;
        auto (*width)(SurfaceId) -> u32;
        auto (*height)(SurfaceId) -> u32;
        auto (*render)(SurfaceId, FrameInfo) -> void;
    } surface;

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
