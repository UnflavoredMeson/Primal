// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "PrimitiveMesh.h"

#include <array>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace primal::import
{

enum class InputKind : u32
{
    fbx,
    primitive,
    image,
    ibl_diffuse,
    ibl_specular,
    brdf_lut,
    list,
};

enum class TextureFormat : u32
{
    automatic,
    bc1,
    bc3,
    bc4,
    bc5,
    bc6h,
    bc7,
    rgba8,
    rgba16f,
    rgba32f,
};

enum class ColorSpace : u32
{
    automatic,
    srgb,
    linear,
};

struct Options
{
    f32 smoothing_angle{178.f};
    bool calculate_normals{true};
    bool calculate_tangents{true};
    bool reverse_handedness{};
    bool coalesce{};
    std::string lod_group;
    std::array<u32, 3> segments{1, 1, 1};
    std::array<f32, 3> size{1.f, 1.f, 1.f};
    TextureFormat format{TextureFormat::automatic};
    ColorSpace color_space{ColorSpace::automatic};
    bool normal_map{};
    u32 mip_levels{};
    f32 alpha_threshold{0.5f};
    bool mirror{};
};

struct Command
{
    InputKind kind{InputKind::fbx};
    std::filesystem::path input;
    std::filesystem::path output;
    tools::PrimitiveMeshType primitive{tools::PrimitiveMeshType::plane};
    Options options;
};

struct BatchArguments
{
    std::filesystem::path manifest;
    std::filesystem::path source_dir;
    std::filesystem::path output_dir;
};

enum class ArgumentError : u32
{
    usage,
    unknown_option,
    bad_value,
    unknown_input,
};

[[nodiscard]] auto parse_arguments(std::span<const std::string_view> args) -> std::expected<Command, ArgumentError>;
[[nodiscard]] auto parse_batch_arguments(std::span<const std::string_view> args)
    -> std::expected<BatchArguments, ArgumentError>;

}
