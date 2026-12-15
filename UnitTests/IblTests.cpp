// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Content/ContentToEngine.h"
#include "ContentTools.h"
#include "EnvMapProcessing.h"
#include "GpuTestHelpers.h"
#include "TextureImporter.h"
#include "VulkanCompute.h"

#include <DirectXTex.h>
#include <doctest.h>

#include <algorithm>
#include <array>
#include <barrier>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <thread>
#include <vector>

namespace
{

using DirectX::Convert;
using DirectX::Image;
using DirectX::ScratchImage;
using DirectX::TEX_FILTER_DEFAULT;
using DirectX::TEX_THRESHOLD_DEFAULT;
using namespace primal;

constexpr f32 tolerance{1.0e-3f};

[[nodiscard]] auto gpu_ready() -> bool
{
    const auto probe{tools::ibl::brdf_integration_lut(16)};
    if (!probe && probe.error() == tools::ibl::IblError::no_device)
    {
        (void)gpu_unavailable("No compatible Vulkan compute device is available");
        return false;
    }
    if (!probe)
    {
        CHECK_MESSAGE(false, "The Vulkan device probe failed with error " << std::to_underlying(probe.error()));
        return false;
    }
    return true;
}

auto check_validation_messages() -> void
{
#ifdef _DEBUG
    CHECK(tools::gpu::validation_message_count() == 0);
#endif
}

struct GpuContextShutdown
{
    ~GpuContextShutdown()
    {
        tools::shutdown_content_tools();
    }
};

auto fill_image(const Image &image, const std::array<f32, 4> color) -> void
{
    for (size_t y{}; y < image.height; ++y)
    {
        for (size_t x{}; x < image.width; ++x)
        {
            std::memcpy(image.pixels + y * image.rowPitch + x * sizeof(color), color.data(), sizeof(color));
        }
    }
}

auto fill_cube(const ScratchImage &cube, const std::array<f32, 4> color) -> void
{
    for (size_t index{}; index < cube.GetImageCount(); ++index)
    {
        fill_image(cube.GetImages()[index], color);
    }
}

[[nodiscard]] auto is_constant(const ScratchImage &image, const std::array<f32, 4> expected) -> bool
{
    for (size_t index{}; index < image.GetImageCount(); ++index)
    {
        const Image &subresource{image.GetImages()[index]};
        for (size_t y{}; y < subresource.height; ++y)
        {
            for (size_t x{}; x < subresource.width; ++x)
            {
                std::array<f32, 4> color{};
                std::memcpy(
                    color.data(), subresource.pixels + y * subresource.rowPitch + x * sizeof(color), sizeof(color));
                for (size_t channel{}; channel < color.size(); ++channel)
                {
                    if (std::abs(color[channel] - expected[channel]) > tolerance)
                    {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

[[nodiscard]] auto reverse_bits(u32 value) -> u32
{
    value = std::rotl(value, 16);
    value = ((value & 0x55555555u) << 1u) | ((value & 0xaaaaaaaau) >> 1u);
    value = ((value & 0x33333333u) << 2u) | ((value & 0xccccccccu) >> 2u);
    value = ((value & 0x0f0f0f0fu) << 4u) | ((value & 0xf0f0f0f0u) >> 4u);
    value = ((value & 0x00ff00ffu) << 8u) | ((value & 0xff00ff00u) >> 8u);
    return value;
}

[[nodiscard]] auto integrate_brdf(const f32 no_v, const f32 roughness) -> std::array<f32, 2>
{
    constexpr f32 pi{std::numbers::pi_v<f32>};
    constexpr u32 sample_count{1024};
    const f32 roughness_squared{roughness * roughness};
    const f32 a{std::max(roughness_squared * roughness_squared, 1.0e-5f)};
    const std::array<f32, 3> view{std::sqrt(1.0f - no_v * no_v), 0.0f, no_v};
    std::array<f32, 2> result{};
    for (u32 sample{}; sample < sample_count; ++sample)
    {
        const f32 xi_x{static_cast<f32>(sample) / static_cast<f32>(sample_count)};
        const f32 xi_y{static_cast<f32>(reverse_bits(sample)) * 2.3283064365386963e-10f};
        const f32 phi{2.0f * pi * xi_x};
        const f32 cos_theta{std::sqrt((1.0f - xi_y) / (1.0f + (a - 1.0f) * xi_y))};
        const f32 sin_theta{std::sqrt(1.0f - cos_theta * cos_theta)};
        const std::array<f32, 3> half_vector{sin_theta * std::cos(phi), sin_theta * std::sin(phi), cos_theta};
        const f32 view_dot_half{view[0] * half_vector[0] + view[1] * half_vector[1] + view[2] * half_vector[2]};
        const std::array<f32, 3> light{
            2.0f * view_dot_half * half_vector[0] - view[0],
            2.0f * view_dot_half * half_vector[1] - view[1],
            2.0f * view_dot_half * half_vector[2] - view[2]};
        const f32 no_l{std::max(light[2], 0.0f)};
        const f32 no_h{std::max(half_vector[2], 0.0f)};
        const f32 vo_h{std::max(view_dot_half, 0.0f)};
        if (no_l > 0.0f)
        {
            const f32 ggx_l{no_v * std::sqrt((-no_l * a + no_l) * no_l + a)};
            const f32 ggx_v{no_l * std::sqrt((-no_v * a + no_v) * no_v + a)};
            const f32 geometry{0.5f / (ggx_v + ggx_l)};
            const f32 visibility{4.0f * no_l * geometry * vo_h / no_h};
            const f32 one_minus_vo_h{1.0f - vo_h};
            const f32 fresnel{one_minus_vo_h * one_minus_vo_h * one_minus_vo_h * one_minus_vo_h * one_minus_vo_h};
            result[0] += (1.0f - fresnel) * visibility;
            result[1] += fresnel * visibility;
        }
    }
    result[0] /= static_cast<f32>(sample_count);
    result[1] /= static_cast<f32>(sample_count);
    return result;
}

}

TEST_SUITE_BEGIN("image based lighting");

TEST_CASE("the GPU cube map from an equirectangular image matches the CPU one [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }

    ScratchImage environment;
    REQUIRE(SUCCEEDED(environment.Initialize2D(DXGI_FORMAT_R32G32B32A32_FLOAT, 128, 64, 1, 1)));
    const Image &source{environment.GetImages()[0]};
    for (size_t y{}; y < source.height; ++y)
    {
        for (size_t x{}; x < source.width; ++x)
        {
            const std::array<f32, 4> color{
                static_cast<f32>(x) / static_cast<f32>(source.width),
                static_cast<f32>(y) / static_cast<f32>(source.height),
                static_cast<f32>(x + y) / static_cast<f32>(source.width + source.height),
                1.0f};
            std::memcpy(source.pixels + y * source.rowPitch + x * sizeof(color), color.data(), sizeof(color));
        }
    }

    for (const bool mirror : {false, true})
    {
        const std::span<const Image> images{environment.GetImages(), environment.GetImageCount()};
        const auto cpu{tools::ibl::equirectangular_to_cubemap_cpu(images, 32, false, mirror)};
        const auto gpu{tools::ibl::equirectangular_to_cubemap(images, 32, false, mirror)};
        REQUIRE(cpu.has_value());
        REQUIRE(gpu.has_value());
        REQUIRE(cpu->GetImageCount() == gpu->GetImageCount());
        for (size_t index{}; index < cpu->GetImageCount(); ++index)
        {
            const Image &cpu_face{cpu->GetImages()[index]};
            const Image &gpu_face{gpu->GetImages()[index]};
            for (size_t y{}; y < cpu_face.height; ++y)
            {
                for (size_t x{}; x < cpu_face.width; ++x)
                {
                    std::array<f32, 4> cpu_color{};
                    std::array<f32, 4> gpu_color{};
                    std::memcpy(
                        cpu_color.data(),
                        cpu_face.pixels + y * cpu_face.rowPitch + x * sizeof(cpu_color),
                        sizeof(cpu_color));
                    std::memcpy(
                        gpu_color.data(),
                        gpu_face.pixels + y * gpu_face.rowPitch + x * sizeof(gpu_color),
                        sizeof(gpu_color));
                    for (size_t channel{}; channel < cpu_color.size(); ++channel)
                    {
                        CHECK(std::abs(cpu_color[channel] - gpu_color[channel]) <= tolerance);
                    }
                }
            }
        }
    }
    check_validation_messages();
}

TEST_CASE("an 8-bit environment keeps its format [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }

    ScratchImage environment;
    REQUIRE(SUCCEEDED(environment.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, 16, 8, 1, 1)));
    const Image &source{environment.GetImages()[0]};
    for (size_t y{}; y < source.height; ++y)
    {
        for (size_t x{}; x < source.width; ++x)
        {
            const std::array<u8, 4> color{
                static_cast<u8>(x * 11), static_cast<u8>(y * 23), static_cast<u8>((x + y) * 7), 255};
            std::memcpy(source.pixels + y * source.rowPitch + x * sizeof(color), color.data(), sizeof(color));
        }
    }
    const std::span<const Image> images{environment.GetImages(), environment.GetImageCount()};
    const auto result{tools::ibl::equirectangular_to_cubemap(images, 8, false, false)};
    REQUIRE(result.has_value());
    CHECK(result->GetMetadata().format == DXGI_FORMAT_R8G8B8A8_UNORM);
    check_validation_messages();
}

TEST_CASE("prefiltering a constant environment keeps it constant [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }

    constexpr std::array<f32, 4> color{0.25f, 0.75f, 1.5f, 1.0f};
    SUBCASE("diffuse")
    {
        ScratchImage source;
        REQUIRE(SUCCEEDED(source.InitializeCube(DXGI_FORMAT_R32G32B32A32_FLOAT, 64, 64, 1, 1)));
        fill_cube(source, color);
        const auto result{tools::ibl::prefilter_diffuse(source, 1024)};
        const u32 error_code{result ? 0u : std::to_underlying(result.error())};
        REQUIRE_MESSAGE(result.has_value(), "diffuse prefilter error code: " << error_code);
        CHECK(result->GetMetadata().width == 32);
        CHECK(result->GetMetadata().mipLevels == 1);
        CHECK(is_constant(*result, color));
    }
    SUBCASE("specular")
    {
        ScratchImage source;
        REQUIRE(SUCCEEDED(source.InitializeCube(DXGI_FORMAT_R32G32B32A32_FLOAT, 256, 256, 1, 6)));
        fill_cube(source, color);
        const auto result{tools::ibl::prefilter_specular(source, 1024)};
        REQUIRE(result.has_value());
        CHECK(result->GetMetadata().width == 256);
        CHECK(result->GetMetadata().mipLevels == 6);
        CHECK(is_constant(*result, color));
    }
    check_validation_messages();
}

TEST_CASE("prefiltering refuses what it can't use [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }

    ScratchImage source;
    REQUIRE(SUCCEEDED(source.Initialize2D(DXGI_FORMAT_R32G32B32A32_FLOAT, 16, 16, 1, 1)));
    const auto diffuse{tools::ibl::prefilter_diffuse(source, 16)};
    const auto specular{tools::ibl::prefilter_specular(source, 16)};
    REQUIRE_FALSE(diffuse.has_value());
    REQUIRE_FALSE(specular.has_value());
    CHECK(diffuse.error() == tools::ibl::IblError::bad_input);
    CHECK(specular.error() == tools::ibl::IblError::bad_input);
    check_validation_messages();
}

TEST_CASE("the BRDF LUT matches a CPU integration [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }

    constexpr u32 sample_count{1024};
    const auto lut{tools::ibl::brdf_integration_lut(sample_count)};
    REQUIRE(lut.has_value());
    CHECK(lut->GetMetadata().format == DXGI_FORMAT_R16G16_FLOAT);

    ScratchImage expanded;
    REQUIRE(SUCCEEDED(Convert(
        *lut->GetImage(0, 0, 0), DXGI_FORMAT_R32G32B32A32_FLOAT, TEX_FILTER_DEFAULT, TEX_THRESHOLD_DEFAULT, expanded)));
    constexpr std::array<std::array<u32, 2>, 8> coordinates{
        {{32, 32}, {64, 128}, {96, 192}, {128, 64}, {160, 96}, {192, 160}, {224, 32}, {240, 224}}};
    const Image &image{expanded.GetImages()[0]};
    for (const auto [x, y] : coordinates)
    {
        std::array<f32, 4> actual{};
        std::memcpy(actual.data(), image.pixels + y * image.rowPitch + x * sizeof(actual), sizeof(actual));
        const auto expected{integrate_brdf(static_cast<f32>(x) / 255.0f, static_cast<f32>(y) / 255.0f)};
        CHECK(std::abs(actual[0] - expected[0]) <= 2.0e-3f);
        CHECK(std::abs(actual[1] - expected[1]) <= 2.0e-3f);
    }
    check_validation_messages();
}

TEST_CASE("prefiltering can compress its result [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }
    tools::TextureData data{};
    data.import_settings.compress = 1;
    data.import_settings.prefer_bc7 = 1;
    data.info.width = 16;
    data.info.height = 16;
    data.info.array_size = 6;
    data.info.mip_levels = 1;
    data.info.format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    data.info.flags =
        content::TextureFlags::is_hdr | content::TextureFlags::has_alpha | content::TextureFlags::is_cube_map;
    constexpr u32 width{16};
    constexpr u32 height{16};
    constexpr u32 row_pitch{width * sizeof(f32) * 4};
    constexpr u32 slice_pitch{row_pitch * height};
    constexpr std::array<f32, 4> color{0.25f, 0.5f, 0.75f, 1.f};
    const auto write_u32 = [&data](const u32 value)
    {
        for (u32 shift{}; shift < 32; shift += 8)
        {
            data.subresource_data.push_back(static_cast<u8>((value >> shift) & 0xff));
        }
    };
    for (u32 face{}; face < 6; ++face)
    {
        write_u32(width);
        write_u32(height);
        write_u32(row_pitch);
        write_u32(slice_pitch);
        for (u32 pixel{}; pixel < width * height; ++pixel)
        {
            const u8 *const bytes{reinterpret_cast<const u8 *>(color.data())};
            data.subresource_data.insert(data.subresource_data.end(), bytes, bytes + sizeof(color));
        }
    }
    tools::prefilter_diffuse_ibl(data);
    REQUIRE(data.info.import_error == tools::ImportError::succeeded);
    CHECK(data.info.width == tools::ibl::diffuse_cubemap_size);
    CHECK(data.info.format == DXGI_FORMAT_BC6H_UF16);
    CHECK((data.info.flags & content::TextureFlags::is_cube_map) != 0);
    CHECK((data.info.flags & content::TextureFlags::is_hdr) != 0);
    check_validation_messages();
}

TEST_CASE("the device is made again after shutdown [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }
    const GpuContextShutdown shutdown{};

    tools::shutdown_content_tools();
    const auto result{tools::ibl::brdf_integration_lut(16)};
    REQUIRE(result.has_value());
    check_validation_messages();
}

TEST_CASE("two threads at once get correct results [gpu]")
{
    if (!gpu_ready())
    {
        return;
    }
    const GpuContextShutdown shutdown{};

    constexpr std::array<f32, 4> color{0.5f, 1.25f, 2.0f, 1.0f};
    std::barrier start{2};
    std::array<bool, 2> valid{};
    std::array<u32, 2> errors{};
    std::array<std::thread, 2> threads;
    for (size_t index{}; index < threads.size(); ++index)
    {
        threads[index] =
            std::thread{[&, index]
                        {
                            ScratchImage source;
                            if (FAILED(source.InitializeCube(DXGI_FORMAT_R32G32B32A32_FLOAT, 32, 32, 1, 1)))
                            {
                                start.arrive_and_wait();
                                return;
                            }
                            fill_cube(source, color);
                            start.arrive_and_wait();
                            const auto result{tools::ibl::prefilter_diffuse(source, 1024)};
                            errors[index] = result ? 0u : std::to_underlying(result.error());
                            valid[index] = result.has_value() && is_constant(*result, color);
                        }};
    }
    for (std::thread &thread : threads)
    {
        thread.join();
    }
    CHECK_MESSAGE(valid[0], "thread 0 prefilter error code: " << errors[0]);
    CHECK_MESSAGE(valid[1], "thread 1 prefilter error code: " << errors[1]);
    check_validation_messages();
}

TEST_CASE("benchmark: image based lighting of a 2048x1024 environment map" * doctest::skip())
{
    if (!gpu_ready())
    {
        return;
    }
    const GpuContextShutdown shutdown{};

    ScratchImage environment;
    REQUIRE(SUCCEEDED(environment.Initialize2D(DXGI_FORMAT_R32G32B32A32_FLOAT, 2048, 1024, 1, 1)));
    fill_image(*environment.GetImage(0, 0, 0), {0.5f, 0.75f, 1.0f, 1.0f});

    const auto start{std::chrono::steady_clock::now()};
    const auto cubemap{tools::ibl::equirectangular_to_cubemap(
        {environment.GetImages(), environment.GetImageCount()}, 256, false, false)};
    REQUIRE(cubemap);
    ScratchImage specular_source;
    REQUIRE(SUCCEEDED(GenerateMipMaps(
        cubemap->GetImages(),
        cubemap->GetImageCount(),
        cubemap->GetMetadata(),
        TEX_FILTER_DEFAULT,
        tools::ibl::roughness_mip_levels,
        specular_source)));
    const auto diffuse{tools::ibl::prefilter_diffuse(*cubemap, 1024)};
    REQUIRE(diffuse);
    const auto specular{tools::ibl::prefilter_specular(specular_source, 1024)};
    REQUIRE(specular);
    const auto brdf{tools::ibl::brdf_integration_lut(1024)};
    REQUIRE(brdf);
    const auto elapsed{std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)};
    MESSAGE("IBL conversion, diffuse/specular prefilter, and BRDF LUT: " << elapsed.count() << " ms");
    CHECK(diffuse->GetMetadata().IsCubemap());
    CHECK(specular->GetMetadata().IsCubemap());
    CHECK(brdf->GetMetadata().width == tools::ibl::brdf_lut_size);
    check_validation_messages();
}

TEST_SUITE_END();
