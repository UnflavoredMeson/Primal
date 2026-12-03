// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PlatformDetection.h"
#include "Common/PrimitiveTypes.h"

#include <memory>

#if !defined(SHIPPING) && PRIMAL_PLATFORM_WINDOWS
namespace primal::content
{
auto load_game() -> bool;
auto unload_game() -> void;

auto load_engine_shaders(const char *path, std::unique_ptr<u8[]> &shaders, u64 &size) -> bool;
}
#endif
