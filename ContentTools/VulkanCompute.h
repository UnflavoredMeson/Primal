// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

#include <DirectXTex.h>

#include <expected>
#include <span>

namespace primal::tools::gpu
{

enum class Shader : u32
{
    equirectangular_to_cube_map,
    prefilter_diffuse,
    prefilter_specular,
    brdf_lut,
    count,
};

struct Constants
{
    u32 cube_map_in_size;
    u32 cube_map_out_size;
    u32 sample_count;
    f32 roughness;
};

struct Input
{
    std::span<const DirectX::Image> images;
    u32 width;
    u32 height;
    u32 layers;
    u32 mip_levels;
};

struct Output
{
    u32 width;
    u32 height;
    u32 layers;
    u32 mip_levels;
    bool is_cubemap;
};

struct Dispatch
{
    Shader shader;
    u32 input_layer;
    bool input_is_cube;
    u32 output_layer;
    u32 output_layer_count;
    u32 output_mip;
    Constants constants;
    u32 group_count_x;
    u32 group_count_y;
    u32 group_count_z;
};

enum class GpuError : u32
{
    no_device,
    no_shaders,
    gpu_failure,
    bad_input,
};

[[nodiscard]] auto run(const Input *input, const Output &output, std::span<const Dispatch> dispatches)
    -> std::expected<DirectX::ScratchImage, GpuError>;
[[nodiscard]] auto validation_message_count() -> u32;
auto shutdown() -> void;

}
