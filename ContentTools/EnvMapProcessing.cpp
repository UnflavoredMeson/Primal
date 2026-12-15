// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported to Vulkan compute by Charles Smith (2026).
#include "EnvMapProcessing.h"

#include "Core/Log.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"
#include "VulkanCompute.h"

#include <DirectXTex.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

import primal.jobs;

namespace primal::tools::ibl
{
namespace
{

[[nodiscard]] auto cube_face_direction(const u32 face, const f32 u, const f32 v) -> math::v3
{
    const math::v3 directions[6]{
        {.x = -u, .y = 1.f, .z = -v},
        {.x = u, .y = -1.f, .z = -v},
        {.x = v, .y = u, .z = 1.f},
        {.x = -v, .y = u, .z = -1.f},
        {.x = 1.f, .y = u, .z = -v},
        {.x = -1.f, .y = -u, .z = -v},
    };
    math::v3 normalized{};
    math::store(normalized, math::normalize3(math::load(directions[face])));
    return normalized;
}

[[nodiscard]] auto direction_to_uv(const math::v3 &direction) -> math::v2
{
    const f32 phi{std::atan2(direction.y, direction.x)};
    const f32 theta{math::acos(direction.z)};
    return {.x = phi * math::inv_two_pi + 0.5f, .y = theta * math::inv_pi};
}

auto sample_cube_face(
    const DirectX::Image &environment,
    const DirectX::Image &face_image,
    const u32 face,
    const bool mirror) -> void
{
    const f32 inverse_width{1.f / static_cast<f32>(face_image.width)};
    const f32 inverse_height{1.f / static_cast<f32>(face_image.height)};
    const u32 environment_width{static_cast<u32>(environment.width)};
    const u32 environment_height{static_cast<u32>(environment.height)};
    constexpr size_t pixel_size{sizeof(f32) * 4};
    for (u32 y{}; y < static_cast<u32>(face_image.height); ++y)
    {
        const f32 v{(static_cast<f32>(y) + 0.5f) * inverse_height * 2.f - 1.f};
        for (u32 x{}; x < static_cast<u32>(face_image.width); ++x)
        {
            const f32 u{(static_cast<f32>(x) + 0.5f) * inverse_width * 2.f - 1.f};
            math::v2 uv{direction_to_uv(cube_face_direction(face, u, v))};
            if (mirror)
            {
                uv.x = 1.f - uv.x;
            }
            const f32 position_x{std::clamp(
                uv.x * static_cast<f32>(environment_width) - 0.5f, 0.0f, static_cast<f32>(environment_width - 1))};
            const f32 position_y{std::clamp(
                uv.y * static_cast<f32>(environment_height) - 0.5f, 0.0f, static_cast<f32>(environment_height - 1))};
            const u32 x0{static_cast<u32>(position_x)};
            const u32 y0{static_cast<u32>(position_y)};
            const u32 x1{std::min(x0 + 1, environment_width - 1)};
            const u32 y1{std::min(y0 + 1, environment_height - 1)};
            const f32 tx{position_x - static_cast<f32>(x0)};
            const f32 ty{position_y - static_cast<f32>(y0)};
            std::array<f32, 4> c00{};
            std::array<f32, 4> c10{};
            std::array<f32, 4> c01{};
            std::array<f32, 4> c11{};
            std::memcpy(c00.data(), environment.pixels + y0 * environment.rowPitch + x0 * pixel_size, pixel_size);
            std::memcpy(c10.data(), environment.pixels + y0 * environment.rowPitch + x1 * pixel_size, pixel_size);
            std::memcpy(c01.data(), environment.pixels + y1 * environment.rowPitch + x0 * pixel_size, pixel_size);
            std::memcpy(c11.data(), environment.pixels + y1 * environment.rowPitch + x1 * pixel_size, pixel_size);
            std::array<f32, 4> color{};
            for (size_t channel{}; channel < color.size(); ++channel)
            {
                const f32 top{c00[channel] + tx * (c10[channel] - c00[channel])};
                const f32 bottom{c01[channel] + tx * (c11[channel] - c01[channel])};
                color[channel] = top + ty * (bottom - top);
            }
            std::memcpy(face_image.pixels + y * face_image.rowPitch + x * pixel_size, color.data(), pixel_size);
        }
    }
}

[[nodiscard]] auto group_count(const u32 size) -> u32
{
    return (size + 15u) / 16u;
}

[[nodiscard]] auto map_error(const gpu::GpuError error) -> IblError
{
    switch (error)
    {
        case gpu::GpuError::no_device: return IblError::no_device;
        case gpu::GpuError::no_shaders: return IblError::no_shaders;
        case gpu::GpuError::gpu_failure: return IblError::gpu_failure;
        case gpu::GpuError::bad_input: return IblError::bad_input;
    }
    return IblError::gpu_failure;
}

[[nodiscard]] auto to_float32(const std::span<const DirectX::Image> images, const DirectX::TexMetadata &metadata)
    -> std::expected<DirectX::ScratchImage, IblError>
{
    DirectX::ScratchImage result;
    if (images.empty())
    {
        return std::unexpected{IblError::bad_input};
    }
    if (metadata.format == DXGI_FORMAT_R32G32B32A32_FLOAT)
    {
        if (FAILED(result.Initialize(metadata)) || result.GetImageCount() != images.size())
        {
            return std::unexpected{IblError::bad_input};
        }
        for (size_t index{}; index < images.size(); ++index)
        {
            if (images[index].pixels == nullptr || images[index].slicePitch != result.GetImages()[index].slicePitch)
            {
                return std::unexpected{IblError::bad_input};
            }
            std::memcpy(result.GetImages()[index].pixels, images[index].pixels, images[index].slicePitch);
        }
        return result;
    }
    if (FAILED(
            DirectX::Convert(
                images.data(),
                images.size(),
                metadata,
                DXGI_FORMAT_R32G32B32A32_FLOAT,
                DirectX::TEX_FILTER_DEFAULT,
                DirectX::TEX_THRESHOLD_DEFAULT,
                result)))
    {
        return std::unexpected{IblError::bad_input};
    }
    return result;
}

[[nodiscard]] auto from_float32(DirectX::ScratchImage &&source, const DXGI_FORMAT format)
    -> std::expected<DirectX::ScratchImage, IblError>
{
    if (format == DXGI_FORMAT_R32G32B32A32_FLOAT)
    {
        return std::move(source);
    }
    DirectX::ScratchImage result;
    if (FAILED(
            DirectX::Convert(
                source.GetImages(),
                source.GetImageCount(),
                source.GetMetadata(),
                format,
                DirectX::TEX_FILTER_DEFAULT,
                DirectX::TEX_THRESHOLD_DEFAULT,
                result)))
    {
        return std::unexpected{IblError::gpu_failure};
    }
    return result;
}

[[nodiscard]] auto valid_cubemap(const DirectX::ScratchImage &images, const u32 minimum_mips) -> bool
{
    const DirectX::TexMetadata &metadata{images.GetMetadata()};
    return metadata.IsCubemap() && metadata.width != 0 && metadata.width == metadata.height &&
           metadata.width <= std::numeric_limits<u32>::max() && metadata.arraySize >= 6 &&
           metadata.arraySize % 6 == 0 && metadata.mipLevels != 0 &&
           metadata.arraySize <= std::numeric_limits<size_t>::max() / metadata.mipLevels &&
           metadata.mipLevels >= minimum_mips && images.GetImages() != nullptr &&
           images.GetImageCount() == metadata.arraySize * metadata.mipLevels;
}

}

auto equirectangular_to_cubemap(
    const std::span<const DirectX::Image> env_maps,
    const u32 cubemap_size,
    const bool use_prefilter_size,
    const bool mirror) -> std::expected<DirectX::ScratchImage, IblError>
{
    if (env_maps.empty() || env_maps.size() > std::numeric_limits<u32>::max() / 6 || env_maps.front().height == 0 ||
        env_maps.front().height > std::numeric_limits<size_t>::max() / 2 ||
        env_maps.front().width != env_maps.front().height * 2 ||
        env_maps.front().width > std::numeric_limits<u32>::max() ||
        env_maps.front().height > std::numeric_limits<u32>::max() || env_maps.front().pixels == nullptr)
    {
        return std::unexpected{IblError::bad_input};
    }
    const DirectX::Image &first{env_maps.front()};
    const u32 size{use_prefilter_size ? specular_cubemap_size : cubemap_size};
    if (size == 0)
    {
        return std::unexpected{IblError::bad_input};
    }
    for (const DirectX::Image &image : env_maps)
    {
        if (image.width != first.width || image.height != first.height || image.format != first.format ||
            image.pixels == nullptr || image.rowPitch < image.width * DirectX::BitsPerPixel(image.format) / 8)
        {
            return std::unexpected{IblError::bad_input};
        }
    }

    std::vector<DirectX::ScratchImage> converted_maps;
    converted_maps.reserve(env_maps.size());
    std::vector<DirectX::Image> input_images;
    input_images.reserve(env_maps.size());
    for (const DirectX::Image &image : env_maps)
    {
        if (image.format == DXGI_FORMAT_R32G32B32A32_FLOAT)
        {
            input_images.emplace_back(image);
            continue;
        }
        converted_maps.emplace_back();
        if (FAILED(
                DirectX::Convert(
                    image,
                    DXGI_FORMAT_R32G32B32A32_FLOAT,
                    DirectX::TEX_FILTER_DEFAULT,
                    DirectX::TEX_THRESHOLD_DEFAULT,
                    converted_maps.back())))
        {
            return std::unexpected{IblError::bad_input};
        }
        const DirectX::Image *const converted_image{converted_maps.back().GetImage(0, 0, 0)};
        if (converted_image == nullptr)
        {
            return std::unexpected{IblError::bad_input};
        }
        input_images.emplace_back(*converted_image);
    }

    const gpu::Input input{
        .images = input_images,
        .width = static_cast<u32>(first.width),
        .height = static_cast<u32>(first.height),
        .layers = static_cast<u32>(input_images.size()),
        .mip_levels = 1,
    };
    const gpu::Output output{
        .width = size,
        .height = size,
        .layers = static_cast<u32>(env_maps.size()) * 6,
        .mip_levels = 1,
        .is_cubemap = true,
    };
    std::vector<gpu::Dispatch> dispatches;
    dispatches.reserve(env_maps.size());
    for (u32 map{}; map < input.layers; ++map)
    {
        dispatches.push_back({
            .shader = gpu::Shader::equirectangular_to_cube_map,
            .input_layer = map,
            .input_is_cube = false,
            .output_layer = map * 6,
            .output_layer_count = 6,
            .output_mip = 0,
            .constants =
                {
                    .cube_map_in_size = input.width,
                    .cube_map_out_size = size,
                    .sample_count = mirror ? 1u : 0u,
                    .roughness = 0.0f,
                },
            .group_count_x = group_count(size),
            .group_count_y = group_count(size),
            .group_count_z = 6,
        });
    }
    auto computed{gpu::run(&input, output, dispatches)};
    if (!computed)
    {
        log::warning(
            log::Category::tools,
            "Vulkan environment conversion failed with error {}; using the CPU implementation",
            std::to_underlying(computed.error()));
        return equirectangular_to_cubemap_cpu(env_maps, cubemap_size, use_prefilter_size, mirror);
    }
    return from_float32(std::move(*computed), first.format);
}

auto equirectangular_to_cubemap_cpu(
    const std::span<const DirectX::Image> env_maps,
    u32 cubemap_size,
    const bool use_prefilter_size,
    const bool mirror) -> std::expected<DirectX::ScratchImage, IblError>
{
    using namespace DirectX;
    if (env_maps.empty() || env_maps.front().height == 0 || env_maps.front().width != env_maps.front().height * 2 ||
        env_maps.front().pixels == nullptr)
    {
        return std::unexpected{IblError::bad_input};
    }
    const Image &first{env_maps.front()};
    for (const Image &image : env_maps)
    {
        if (image.width != first.width || image.height != first.height || image.format != first.format ||
            image.pixels == nullptr)
        {
            return std::unexpected{IblError::bad_input};
        }
    }
    cubemap_size = use_prefilter_size ? specular_cubemap_size : cubemap_size;
    if (cubemap_size == 0)
    {
        return std::unexpected{IblError::bad_input};
    }

    ScratchImage cube_float;
    if (FAILED(
            cube_float.InitializeCube(DXGI_FORMAT_R32G32B32A32_FLOAT, cubemap_size, cubemap_size, env_maps.size(), 1)))
    {
        return std::unexpected{IblError::bad_input};
    }
    for (size_t map_index{}; map_index < env_maps.size(); ++map_index)
    {
        ScratchImage map_scratch;
        const Image *map_source{&env_maps[map_index]};
        if (map_source->format != DXGI_FORMAT_R32G32B32A32_FLOAT)
        {
            if (FAILED(Convert(
                    *map_source,
                    DXGI_FORMAT_R32G32B32A32_FLOAT,
                    TEX_FILTER_DEFAULT,
                    TEX_THRESHOLD_DEFAULT,
                    map_scratch)))
            {
                return std::unexpected{IblError::bad_input};
            }
            map_source = map_scratch.GetImage(0, 0, 0);
        }
        const Image *const first_face{cube_float.GetImages() + map_index * 6};
        jobs::parallel_for(
            6,
            1,
            [map_source, first_face, mirror](const u32 begin, const u32 end)
            {
                for (u32 face{begin}; face < end; ++face)
                {
                    sample_cube_face(*map_source, first_face[face], face, mirror);
                }
            });
    }

    if (first.format == DXGI_FORMAT_R32G32B32A32_FLOAT)
    {
        return cube_float;
    }
    ScratchImage result;
    if (FAILED(Convert(
            cube_float.GetImages(),
            cube_float.GetImageCount(),
            cube_float.GetMetadata(),
            first.format,
            TEX_FILTER_DEFAULT,
            TEX_THRESHOLD_DEFAULT,
            result)))
    {
        return std::unexpected{IblError::bad_input};
    }
    return result;
}

auto prefilter_diffuse(const DirectX::ScratchImage &cubemaps, const u32 sample_count)
    -> std::expected<DirectX::ScratchImage, IblError>
{
    const DirectX::TexMetadata &metadata{cubemaps.GetMetadata()};
    if (!valid_cubemap(cubemaps, 1) || sample_count == 0 || metadata.width > std::numeric_limits<u32>::max() ||
        metadata.arraySize > std::numeric_limits<u32>::max() || metadata.mipLevels > std::numeric_limits<u32>::max())
    {
        return std::unexpected{IblError::bad_input};
    }
    const auto source{to_float32({cubemaps.GetImages(), cubemaps.GetImageCount()}, metadata)};
    if (!source)
    {
        return std::unexpected{source.error()};
    }
    const u32 layers{static_cast<u32>(metadata.arraySize)};
    const u32 input_size{static_cast<u32>(metadata.width)};
    const gpu::Input input{
        .images = {source->GetImages(), source->GetImageCount()},
        .width = input_size,
        .height = input_size,
        .layers = layers,
        .mip_levels = static_cast<u32>(metadata.mipLevels),
    };
    const gpu::Output output{
        .width = diffuse_cubemap_size,
        .height = diffuse_cubemap_size,
        .layers = layers,
        .mip_levels = 1,
        .is_cubemap = true,
    };
    std::vector<gpu::Dispatch> dispatches;
    dispatches.reserve(layers / 6);
    for (u32 layer{}; layer < layers; layer += 6)
    {
        dispatches.push_back({
            .shader = gpu::Shader::prefilter_diffuse,
            .input_layer = layer,
            .input_is_cube = true,
            .output_layer = layer,
            .output_layer_count = 6,
            .output_mip = 0,
            .constants =
                {
                    .cube_map_in_size = input_size,
                    .cube_map_out_size = diffuse_cubemap_size,
                    .sample_count = sample_count,
                    .roughness = 0.0f,
                },
            .group_count_x = group_count(diffuse_cubemap_size),
            .group_count_y = group_count(diffuse_cubemap_size),
            .group_count_z = 6,
        });
    }
    auto computed{gpu::run(&input, output, dispatches)};
    if (!computed)
    {
        return std::unexpected{map_error(computed.error())};
    }
    return from_float32(std::move(*computed), metadata.format);
}

auto prefilter_specular(const DirectX::ScratchImage &cubemaps, const u32 sample_count)
    -> std::expected<DirectX::ScratchImage, IblError>
{
    if (!valid_cubemap(cubemaps, roughness_mip_levels) || sample_count == 0 ||
        cubemaps.GetMetadata().width != specular_cubemap_size ||
        cubemaps.GetMetadata().width > std::numeric_limits<u32>::max() ||
        cubemaps.GetMetadata().arraySize > std::numeric_limits<u32>::max())
    {
        return std::unexpected{IblError::bad_input};
    }
    const DirectX::TexMetadata &metadata{cubemaps.GetMetadata()};
    const auto source{to_float32({cubemaps.GetImages(), cubemaps.GetImageCount()}, metadata)};
    if (!source)
    {
        return std::unexpected{source.error()};
    }
    const u32 layers{static_cast<u32>(metadata.arraySize)};
    const gpu::Input input{
        .images = {source->GetImages(), source->GetImageCount()},
        .width = specular_cubemap_size,
        .height = specular_cubemap_size,
        .layers = layers,
        .mip_levels = static_cast<u32>(metadata.mipLevels),
    };
    const gpu::Output output{
        .width = specular_cubemap_size,
        .height = specular_cubemap_size,
        .layers = layers,
        .mip_levels = roughness_mip_levels,
        .is_cubemap = true,
    };
    std::vector<gpu::Dispatch> dispatches;
    dispatches.reserve(size_t{layers / 6} * (roughness_mip_levels - 1));
    for (u32 layer{}; layer < layers; layer += 6)
    {
        for (u32 mip{1}; mip < roughness_mip_levels; ++mip)
        {
            const u32 mip_size{std::max(specular_cubemap_size >> mip, 1u)};
            dispatches.push_back({
                .shader = gpu::Shader::prefilter_specular,
                .input_layer = layer,
                .input_is_cube = true,
                .output_layer = layer,
                .output_layer_count = 6,
                .output_mip = mip,
                .constants =
                    {
                        .cube_map_in_size = specular_cubemap_size,
                        .cube_map_out_size = mip_size,
                        .sample_count = sample_count,
                        .roughness = static_cast<f32>(mip) / static_cast<f32>(roughness_mip_levels),
                    },
                .group_count_x = group_count(mip_size),
                .group_count_y = group_count(mip_size),
                .group_count_z = 6,
            });
        }
    }
    auto computed{gpu::run(&input, output, dispatches)};
    if (!computed)
    {
        return std::unexpected{map_error(computed.error())};
    }
    for (u32 layer{}; layer < layers; ++layer)
    {
        const DirectX::Image *const source_image{source->GetImage(0, layer, 0)};
        const DirectX::Image *const destination{computed->GetImages() + size_t{layer} * roughness_mip_levels};
        if (source_image == nullptr || destination == nullptr)
        {
            return std::unexpected{IblError::gpu_failure};
        }
        const size_t row_size{size_t{specular_cubemap_size} * sizeof(f32) * 4};
        for (size_t row{}; row < destination->height; ++row)
        {
            std::memcpy(
                destination->pixels + row * destination->rowPitch,
                source_image->pixels + row * source_image->rowPitch,
                row_size);
        }
    }
    return from_float32(std::move(*computed), metadata.format);
}

auto brdf_integration_lut(const u32 sample_count) -> std::expected<DirectX::ScratchImage, IblError>
{
    if (sample_count == 0)
    {
        return std::unexpected{IblError::bad_input};
    }
    const gpu::Output output{
        .width = brdf_lut_size,
        .height = brdf_lut_size,
        .layers = 1,
        .mip_levels = 1,
        .is_cubemap = false,
    };
    const gpu::Dispatch dispatch{
        .shader = gpu::Shader::brdf_lut,
        .input_layer = 0,
        .input_is_cube = false,
        .output_layer = 0,
        .output_layer_count = 1,
        .output_mip = 0,
        .constants =
            {
                .cube_map_in_size = 0,
                .cube_map_out_size = brdf_lut_size,
                .sample_count = sample_count,
                .roughness = 0.0f,
            },
        .group_count_x = group_count(brdf_lut_size),
        .group_count_y = group_count(brdf_lut_size),
        .group_count_z = 1,
    };
    auto computed{gpu::run(nullptr, output, std::span{&dispatch, 1})};
    if (!computed)
    {
        return std::unexpected{map_error(computed.error())};
    }
    return from_float32(std::move(*computed), DXGI_FORMAT_R16G16_FLOAT);
}

auto shutdown() -> void
{
    ::primal::tools::gpu::shutdown();
}

}
