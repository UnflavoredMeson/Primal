// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Content/ContentToEngine.h"
#include "Graphics/Renderer.h"

#include <filesystem>
#include <span>

namespace primal::shader_hot_reload
{

auto watch_engine_shaders(graphics::GraphicsPlatform platform) -> void;
auto watch_shader_pack(
    const std::filesystem::path &manifest,
    std::span<const content::ShaderPackGroup> groups,
    graphics::GraphicsPlatform platform) -> void;
auto update(bool check_now = false) -> bool;
[[nodiscard]] auto is_compiling() -> bool;
auto stop() -> void;

}
