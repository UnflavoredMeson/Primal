// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"
#include "Graphics/Shaders/EngineShaders.h"

namespace primal::graphics::d3d12::shaders
{

auto initialize() -> bool;
auto shutdown() -> void;
auto reload() -> bool;

auto get_engine_shader(graphics::EngineShader::Id id) -> D3D12_SHADER_BYTECODE;
}
