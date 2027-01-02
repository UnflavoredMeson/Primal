// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

#include <DirectXTex.h>

#include <filesystem>
#include <vector>

namespace primal::tools
{

struct ImportError
{
    enum ErrorCode : u32
    {
        succeeded = 0,
        unknown,
        compress,
        decompress,
        load,
        mipmap_generation,
        max_size_exceeded,
        size_mismatch,
        format_mismatch,
        file_not_found,
        need_six_images,
        no_device, // for prefiltering
    };
};

struct TextureDimension
{
    enum Dimension : u32
    {
        texture_1d,
        texture_2d,
        texture_3d,
        texture_cube
    };
};

struct TextureImportSettings
{
    std::vector<std::filesystem::path> sources;
    u32 dimension{TextureDimension::texture_2d};
    u32 mip_levels{1};
    f32 alpha_threshold{0.5f};
    u32 prefer_bc7{};
    u32 output_format{};
    u32 compress{};
    u32 cubemap_size{256};
    u32 mirror_cubemap{};
    u32 prefilter_cubemap{};
};

struct TextureInfo
{
    u32 width{};
    u32 height{};
    u32 array_size{};
    u32 mip_levels{};
    u32 format{};
    u32 import_error{ImportError::succeeded};
    u32 flags{};
};

struct TextureData
{
    static constexpr u32 max_mips{14};
    std::vector<u8> subresource_data;
    std::vector<u8> icon;
    TextureInfo info{};
    TextureImportSettings import_settings{};
};

inline constexpr u32 compression_strip_height{64};

auto import_texture(TextureData &data) -> void;
auto decompress(TextureData &data) -> void;
auto prefilter_diffuse_ibl(TextureData &data) -> void;
auto prefilter_specular_ibl(TextureData &data) -> void;
auto compute_brdf_integration_lut(TextureData &data) -> void;

[[nodiscard]] auto compress_strips(
    const DirectX::Image &source,
    DXGI_FORMAT format,
    DirectX::ScratchImage &destination,
    f32 alpha_threshold = 0.5f) -> HRESULT;

}
