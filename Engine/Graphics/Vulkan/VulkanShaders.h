// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Graphics/Shaders/EngineShaders.h"
#include "VulkanCommonHeaders.h"
#include "VulkanHelpers.h"

// The engine shaders (the counterpart of D3D12Shaders.h): the SPIR-V of the fullscreen triangle and the post-process,
// loaded from ./shaders/vulkan/shaders.bin.
namespace primal::graphics::vulkan::shaders
{

// The ids and the order of the shaders in the blob: Graphics/Shaders/EngineShaders.h.
using graphics::EngineShader;

auto initialize() -> bool;
auto shutdown() -> void;
// Loads the engine shaders again (the shader hot reload). Keeps the old ones and returns false when it can't. The byte
// code from get_engine_shader() before the call is invalid after it: the pipelines made from it are made again.
auto reload() -> bool;

// The SPIR-V of an engine shader (the entry point is "main", see vkx::spirv_entry_point).
[[nodiscard]] auto get_engine_shader(EngineShader::Id id) -> vkx::ShaderBytecode;

}
