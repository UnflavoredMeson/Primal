// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"
#include "VulkanSurface.h"

namespace primal::graphics::vulkan::core
{

auto initialize() -> bool;
auto shutdown() -> void;

auto set_option(RendererOption option, const void *const parameter, u32 parameter_size) -> void;
auto get_option(RendererOption option, void *const parameter, u32 parameter_size) -> void;

auto create_surface(platform::Window window) -> Surface;
auto remove_surface(SurfaceId id) -> void;
auto resize_surface(SurfaceId id, u32 width, u32 height) -> void;
[[nodiscard]] auto surface_width(SurfaceId id) -> u32;
[[nodiscard]] auto surface_height(SurfaceId id) -> u32;
auto render_surface(SurfaceId id, FrameInfo info) -> void;

[[nodiscard]] auto validation_stats() -> ValidationStats;
}
