// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PlatformDetection.h"
#include "Common/PrimitiveTypes.h"

#include <DirectXTex.h>

#include <filesystem>
#include <span>

namespace primal::tools
{

[[nodiscard]] auto is_srgb_file(std::span<const u8> bytes) -> bool;

#if !PRIMAL_PLATFORM_WINDOWS
[[nodiscard]] auto load_from_stb_file(const std::filesystem::path &file, bool ignore_srgb, DirectX::ScratchImage &image)
    -> HRESULT;
#endif

}
