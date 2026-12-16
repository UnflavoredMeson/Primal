// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Graphics/Renderer.h"

namespace primal::graphics
{
struct PlatformInterface;

namespace d3d12
{
auto get_platform_interface(PlatformInterface &pi) -> void;
auto validation_stats() -> ValidationStats;
}
}
