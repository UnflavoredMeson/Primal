// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PlatformDetection.h"
#include "Graphics/Renderer.h"
#include "Test.h"

// The backend the renderer test runs on: D3D12 on Windows, Vulkan on Linux.
#if PRIMAL_PLATFORM_WINDOWS
constexpr primal::graphics::GraphicsPlatform test_graphics_platform{primal::graphics::GraphicsPlatform::direct3d12};
#else
constexpr primal::graphics::GraphicsPlatform test_graphics_platform{primal::graphics::GraphicsPlatform::vulkan};
#endif

class EngineTest : public Test
{
  public:
    auto initialize() -> bool override;
    auto run(float dt) -> void override;
    auto shutdown() -> void override;
};
