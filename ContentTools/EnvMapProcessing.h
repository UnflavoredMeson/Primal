// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

#include <DirectXTex.h>

#include <expected>
#include <span>

namespace primal::tools::ibl
{

enum class IblError : u32
{
    no_device,
    no_shaders,
    gpu_failure,
    bad_input,
};

inline constexpr u32 diffuse_cubemap_size{32};
inline constexpr u32 specular_cubemap_size{256};
inline constexpr u32 roughness_mip_levels{6};
inline constexpr u32 brdf_lut_size{256};

[[nodiscard]] auto equirectangular_to_cubemap(
    std::span<const DirectX::Image> env_maps,
    u32 cubemap_size,
    bool use_prefilter_size,
    bool mirror) -> std::expected<DirectX::ScratchImage, IblError>;

[[nodiscard]] auto equirectangular_to_cubemap_cpu(
    std::span<const DirectX::Image> env_maps,
    u32 cubemap_size,
    bool use_prefilter_size,
    bool mirror) -> std::expected<DirectX::ScratchImage, IblError>;

[[nodiscard]] auto prefilter_diffuse(const DirectX::ScratchImage &cubemaps, u32 sample_count)
    -> std::expected<DirectX::ScratchImage, IblError>;
[[nodiscard]] auto prefilter_specular(const DirectX::ScratchImage &cubemaps, u32 sample_count)
    -> std::expected<DirectX::ScratchImage, IblError>;
[[nodiscard]] auto brdf_integration_lut(u32 sample_count) -> std::expected<DirectX::ScratchImage, IblError>;
auto shutdown() -> void;

}
