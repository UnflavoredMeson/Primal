// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#if 0
#include "ToolsCommon.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <DirectXTex.h>
#include <dxgi1_6.h>

using namespace DirectX;
using namespace Microsoft::WRL;

namespace primal::tools
{
namespace
{

namespace shaders
{
#include "EnvMapProcessing_ComputeBrdfIntegrationLutCS.inc"
#include "EnvMapProcessing_EquirectangularToCubeMapCS.inc"
#include "EnvMapProcessing_PrefilterDiffuseEnvMapCS.inc"
#include "EnvMapProcessing_PrefilterSpecularEnvMapCS.inc"
};

constexpr u32 prefiltered_diffuse_cubemap_size{32};
constexpr u32 prefiltered_specular_cubemap_size{256};
constexpr u32 roughness_mip_levels{6};
constexpr u32 brdf_integration_lut_size{256};

struct ShaderConstants
{
    u32 CubeMapInSize;
    u32 CubeMapOutSize;
    u32 SampleCount;
    f32 Roughness;

private:
    //    u32 _pad[1];
};

auto get_sample_direction_equirectangular(const u32 face, const f32 u, const f32 v) -> math::v3
{
    math::v3 directions[6]{
        {-u, 1.f, -v},  // X+ Left
        {u, -1.f, -v},  // X- Right
        {v, u, 1.f},    // Y+ Bottom
        {-v, u, -1.f},  // Y- Top
        {1.f, u, -v},   // Z+ Front
        {-1.f, -u, -v}, // Z- Back
    };

    const math::vec dir{math::normalize3(math::load(directions[face]))};
    math::v3 normalized_dir;
    math::store(normalized_dir, dir);

    return normalized_dir;
}

auto direction_to_equirectangular(const math::v3 &dir) -> math::v2
{
    const f32 phi{atan2f(dir.y, dir.x)};
    const f32 theta{math::acos(dir.z)};
    const f32 s{phi * math::inv_two_pi + 0.5f};
    const f32 t{theta * math::inv_pi};

    return {s, t};
}

auto sample_cube_face(const Image &env_map, const Image &cube_face, const u32 face_index, const bool mirror) -> void
{
    assert(cube_face.width == cube_face.height);
    const f32 inv_width{1.f / static_cast<f32>(cube_face.width)};
    const f32 inv_height{1.f / static_cast<f32>(cube_face.height)};
    const u32 row_pitch{static_cast<u32>(cube_face.rowPitch)};
    const u32 env_width{static_cast<u32>(env_map.width) - 1};
    const u32 env_height{static_cast<u32>(env_map.height) - 1};
    const u32 env_row_pitch{static_cast<u32>(env_map.rowPitch)};
    // assume both env_map and cube_face are using DXGI_FORMAT_R32G32B32A32_FLOAT
    constexpr u32 bytes_per_pixel{sizeof(f32) * 4};

    for (u32 y{0}; y < cube_face.height; ++y)
    {
        const f32 v{(y * inv_height) * 2.f - 1.f};

        for (u32 x{0}; x < cube_face.width; ++x)
        {
            const f32 u{(x * inv_width) * 2.f - 1.f};

            const math::v3 sample_direction{get_sample_direction_equirectangular(face_index, u, v)};
            math::v2 uv{direction_to_equirectangular(sample_direction)};
            assert(uv.x >= 0.f && uv.x <= 1.f && uv.y >= 0.f && uv.y <= 1.f);

            if (mirror)
            {
                uv.x = 1.f - uv.x;
            }
            const f32 pos_x{uv.x * env_width};
            const f32 pos_y{uv.y * env_height};
            u8 *dst_pixel{&cube_face.pixels[row_pitch * y + x * bytes_per_pixel]};

            u8 *const src_pixel{
                &env_map.pixels[env_row_pitch * static_cast<u32>(pos_y) + static_cast<u32>(pos_x) * bytes_per_pixel]};
            memcpy(dst_pixel, src_pixel, bytes_per_pixel);
        }
    }
}

void reset_d3d11_context(ID3D11DeviceContext *ctx)
{
    u8 zero_mem_block[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT * sizeof(void *)];
    memset(&zero_mem_block, 0, sizeof(zero_mem_block));

    ctx->CSSetUnorderedAccessViews(
        0,
        D3D11_1_UAV_SLOT_COUNT,
        reinterpret_cast<ID3D11UnorderedAccessView **>(&zero_mem_block[0]),
        nullptr);
    ctx->CSSetShaderResources(
        0,
        D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT,
        reinterpret_cast<ID3D11ShaderResourceView **>(&zero_mem_block[0]));
    ctx->CSSetConstantBuffers(
        0,
        D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT,
        reinterpret_cast<ID3D11Buffer **>(&zero_mem_block[0]));
}

HRESULT
set_constants(ID3D11DeviceContext *ctx, ID3D11Buffer *constant_buffer, ShaderConstants constants)
{
    D3D11_MAPPED_SUBRESOURCE mapped_buffer{};
    HRESULT hr{ctx->Map(constant_buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped_buffer)};
    if (FAILED(hr) || !mapped_buffer.pData)
    {
        return hr;
    }

    memcpy(mapped_buffer.pData, &constants, sizeof(ShaderConstants));
    ctx->Unmap(constant_buffer, 0);
    return hr;
}

HRESULT
create_constant_buffer(ID3D11Device *device, ID3D11Buffer **constant_buffer)
{
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = sizeof(ShaderConstants);
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    desc.MiscFlags = 0;
    desc.StructureByteStride = 0;

    HRESULT hr{device->CreateBuffer(&desc, nullptr, constant_buffer)};
    return hr;
}

HRESULT
create_linear_sampler(ID3D11Device *device, ID3D11SamplerState **linear_sampler)
{
    D3D11_SAMPLER_DESC desc{};
    desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    desc.MinLOD = 0;
    desc.MaxLOD = D3D11_FLOAT32_MAX;

    return device->CreateSamplerState(&desc, linear_sampler);
}

HRESULT
create_cubemap_srv(
    ID3D11Device *device,
    DXGI_FORMAT format,
    u32 first_array_slice,
    u32 mip_levels,
    ID3D11Resource *cubemaps,
    ID3D11ShaderResourceView **cubemap_srv)
{
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = format;
    desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
    desc.TextureCubeArray.NumCubes = 1;
    desc.TextureCubeArray.First2DArrayFace = first_array_slice;
    desc.TextureCubeArray.MipLevels = mip_levels;

    return device->CreateShaderResourceView(cubemaps, &desc, cubemap_srv);
}

HRESULT
create_texture_2d_uav(
    ID3D11Device *device,
    DXGI_FORMAT format,
    u32 array_size,
    u32 first_array_slice,
    u32 mip_slice,
    ID3D11Resource *texture,
    ID3D11UnorderedAccessView **texture_uav)
{
    D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};
    desc.Format = format;
    desc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
    desc.Texture2DArray.ArraySize = array_size;
    desc.Texture2DArray.FirstArraySlice = first_array_slice;
    desc.Texture2DArray.MipSlice = mip_slice;

    return device->CreateUnorderedAccessView(texture, &desc, texture_uav);
}

HRESULT
download_texture_2d(
    ID3D11DeviceContext *ctx,
    u32 width,
    u32 height,
    u32 array_size,
    u32 mip_levels,
    DXGI_FORMAT format,
    bool is_cubemap,
    ID3D11Texture2D *gpu_resource,
    ID3D11Texture2D *cpu_resource,
    ScratchImage &result)
{
    ctx->CopyResource(cpu_resource, gpu_resource);

    HRESULT hr{
        is_cubemap
            ? result.InitializeCube(format, width, height, array_size / 6, mip_levels)
            : result.Initialize2D(format, width, height, array_size, mip_levels)};

    if (FAILED(hr))
    {
        return hr;
    }

    for (u32 img_idx{0}; img_idx < array_size; ++img_idx)
    {
        for (u32 mip{0}; mip < mip_levels; ++mip)
        {
            D3D11_MAPPED_SUBRESOURCE mapped_resource{};
            const u32 resource_idx{mip + (img_idx * mip_levels)};
            hr = ctx->Map(cpu_resource, resource_idx, D3D11_MAP_READ, 0, &mapped_resource);
            if (FAILED(hr))
            {
                result.Release();
                return hr;
            }

            const Image &img{*result.GetImage(mip, img_idx, 0)};
            u8 *src{static_cast<u8 *>(mapped_resource.pData)};
            u8 *dst{img.pixels};

            for (u32 row{0}; row < img.height; ++row)
            {
                memcpy(dst, src, img.rowPitch);
                src += mapped_resource.RowPitch;
                dst += img.rowPitch;
            }

            ctx->Unmap(cpu_resource, resource_idx);
        }
    }

    return hr;
}

void dispatch(
    ID3D11DeviceContext * ctx,
    ID3D11ShaderResourceView * *const srv_array,
    ID3D11UnorderedAccessView * *const uav_array,
    ID3D11Buffer * *const buffers_array,
    ID3D11SamplerState * *const samplers_array,
    ID3D11ComputeShader * shader,
    math::u32v3 group_count)
{
    ctx->CSSetShaderResources(0, 1, srv_array);
    ctx->CSSetUnorderedAccessViews(0, 1, uav_array, nullptr);
    ctx->CSSetConstantBuffers(0, 1, &buffers_array[0]);
    ctx->CSSetSamplers(0, 1, &samplers_array[0]);
    ctx->CSSetShader(shader, nullptr, 0);
    ctx->Dispatch(group_count.x, group_count.y, group_count.z);
}

}

HRESULT
equirectangular_to_cubemap(
    const Image *env_maps,
    u32 env_map_count,
    u32 cubemap_size,
    bool use_prefilter_size,
    bool mirror_cubemap,
    ScratchImage &cube_maps)
{
    if (use_prefilter_size)
    {
        cubemap_size = prefiltered_specular_cubemap_size;
    }

    assert(env_maps && env_map_count);
    HRESULT hr{S_OK};

    // Initialize 1 texture cube for each image.
    ScratchImage working_scratch{};
    hr = working_scratch.InitializeCube(DXGI_FORMAT_R32G32B32A32_FLOAT, cubemap_size, cubemap_size, env_map_count, 1);
    if (FAILED(hr))
    {
        return hr;
    }

    for (u32 i{0}; i < env_map_count; ++i)
    {
        const Image &env_map{env_maps[i]};
        assert(math::is_equal(static_cast<f32>(env_map.width) / static_cast<f32>(env_map.height), 2.f));

        // NOTE: all env_maps are equirectangular images with the same size and format.
        //       We already checked for matching size and format in the main import function.
        //       Here we convert each env_map to a linear color space 32-bit float for easier sampling.
        ScratchImage f32_env_map{};
        if (env_maps[0].format != DXGI_FORMAT_R32G32B32A32_FLOAT)
        {
            hr = Convert(
                env_map,
                DXGI_FORMAT_R32G32B32A32_FLOAT,
                TEX_FILTER_DEFAULT,
                TEX_THRESHOLD_DEFAULT,
                f32_env_map);
            if (FAILED(hr))
            {
                return hr;
            }
        }
        else
        {
            f32_env_map.InitializeFromImage(env_map);
        }

        assert(f32_env_map.GetImageCount() == 1);
        const Image *dst_images{&working_scratch.GetImages()[i * 6]};
        const Image &env_map_image{f32_env_map.GetImages()[i]};
        const bool mirror{mirror_cubemap};

        std::thread threads[]{
            std::thread{[&]
            {
                sample_cube_face(env_map_image, dst_images[0], 0, mirror);
            }},
            std::thread{[&]
            {
                sample_cube_face(env_map_image, dst_images[1], 1, mirror);
            }},
            std::thread{[&]
            {
                sample_cube_face(env_map_image, dst_images[2], 2, mirror);
            }},
            std::thread{[&]
            {
                sample_cube_face(env_map_image, dst_images[3], 3, mirror);
            }},
            std::thread{[&]
            {
                sample_cube_face(env_map_image, dst_images[4], 4, mirror);
            }},
        };

        sample_cube_face(f32_env_map.GetImages()[i], dst_images[5], 5, mirror);

        for (u32 face{0}; face < 5; ++face)
        {
            threads[face].join();
        }
    }

    if (env_maps[0].format != DXGI_FORMAT_R32G32B32A32_FLOAT)
    {
        hr = Convert(
            working_scratch.GetImages(),
            working_scratch.GetImageCount(),
            working_scratch.GetMetadata(),
            env_maps[0].format,
            TEX_FILTER_DEFAULT,
            TEX_THRESHOLD_DEFAULT,
            cube_maps);
    }
    else
    {
        cube_maps = std::move(working_scratch);
    }

    return hr;
}

HRESULT
equirectangular_to_cubemap(
    ID3D11Device *device,
    const Image *env_maps,
    u32 env_map_count,
    u32 cubemap_size,
    bool use_prefilter_size,
    bool mirror_cubemap,
    ScratchImage &cubemaps_out)
{
    if (use_prefilter_size)
    {
        cubemap_size = prefiltered_specular_cubemap_size;
    }

    assert(env_maps && env_map_count);
    const DXGI_FORMAT format{env_maps[0].format};
    const u32 array_size{env_map_count * 6};
    ComPtr<ID3D11DeviceContext> ctx{};
    device->GetImmediateContext(ctx.GetAddressOf());
    assert(ctx.Get());

    HRESULT hr{S_OK};

    // Create output resources
    ComPtr<ID3D11Texture2D> cubemaps{};
    ComPtr<ID3D11Texture2D> cubemaps_cpu{};
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = cubemap_size;
        desc.MipLevels = 1;
        desc.ArraySize = array_size;
        desc.Format = format;
        desc.SampleDesc = {1, 0};
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        desc.CPUAccessFlags = 0;
        desc.MiscFlags = 0;

        hr = device->CreateTexture2D(&desc, nullptr, cubemaps.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

        hr = device->CreateTexture2D(&desc, nullptr, cubemaps_cpu.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }
    }

    ComPtr<ID3D11ComputeShader> shader{};
    hr = device->CreateComputeShader(
        shaders::EnvMapProcessing_EquirectangularToCubeMapCS,
        sizeof(shaders::EnvMapProcessing_EquirectangularToCubeMapCS),
        nullptr,
        shader.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    ComPtr<ID3D11Buffer> constant_buffer{};
    {
        hr = create_constant_buffer(device, constant_buffer.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        ShaderConstants constants{};
        constants.CubeMapOutSize = cubemap_size;
        // Misusing sampleCount as a toggle for mirroring the cubemap.
        constants.SampleCount = mirror_cubemap ? 1 : 0;
        hr = set_constants(ctx.Get(), constant_buffer.Get(), constants);
        if (FAILED(hr))
        {
            return hr;
        }
    }

    ComPtr<ID3D11SamplerState> linear_sampler{};
    hr = create_linear_sampler(device, linear_sampler.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    reset_d3d11_context(ctx.Get());

    for (u32 i{0}; i < env_map_count; ++i)
    {
        ComPtr<ID3D11UnorderedAccessView> cubemap_uav{};
        hr = create_texture_2d_uav(
            device,
            env_maps[0].format,
            6,
            i * 6,
            0,
            cubemaps.Get(),
            cubemap_uav.ReleaseAndGetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        const Image &src{env_maps[i]};

        // Upload source image to GPU
        ComPtr<ID3D11Texture2D> env_map{};
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = static_cast<u32>(src.width);
            desc.Height = static_cast<u32>(src.height);
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = format;
            desc.SampleDesc = {1, 0};
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            desc.CPUAccessFlags = 0;
            desc.MiscFlags = 0;

            D3D11_SUBRESOURCE_DATA data{};
            data.pSysMem = src.pixels;
            data.SysMemPitch = static_cast<u32>(src.rowPitch);

            hr = device->CreateTexture2D(&desc, &data, env_map.ReleaseAndGetAddressOf());
            if (FAILED(hr))
            {
                return hr;
            }
        };

        ComPtr<ID3D11ShaderResourceView> env_map_srv{};
        hr = device->CreateShaderResourceView(env_map.Get(), nullptr, env_map_srv.ReleaseAndGetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        const u32 block_size{(cubemap_size + 15) >> 4};
        dispatch(
            ctx.Get(),
            env_map_srv.GetAddressOf(),
            cubemap_uav.GetAddressOf(),
            constant_buffer.GetAddressOf(),
            linear_sampler.GetAddressOf(),
            shader.Get(),
            {block_size, block_size, 6});
    }

    reset_d3d11_context(ctx.Get());
    return download_texture_2d(
        ctx.Get(),
        cubemap_size,
        cubemap_size,
        array_size,
        1,
        format,
        true,
        cubemaps.Get(),
        cubemaps_cpu.Get(),
        cubemaps_out);
}

HRESULT
prefilter_diffuse(
    ID3D11Device *device,
    const ScratchImage &cubemaps,
    u32 sample_count,
    ScratchImage &prefiltered_diffuse)
{
    const TexMetadata &meta_data{cubemaps.GetMetadata()};
    const u32 array_size{static_cast<u32>(meta_data.arraySize)};
    const u32 cubemap_count{array_size / 6};
    assert(device && meta_data.IsCubemap() && cubemap_count && !(array_size % 6));
    ComPtr<ID3D11DeviceContext> ctx{};
    device->GetImmediateContext(ctx.GetAddressOf());
    assert(ctx.Get());

    HRESULT hr{S_OK};

    // Upload source cubemaps and create output resources
    ComPtr<ID3D11Texture2D> cubemaps_in{};
    ComPtr<ID3D11Texture2D> cubemaps_out{};
    ComPtr<ID3D11Texture2D> cubemaps_cpu{};
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<u32>(meta_data.width);
        desc.Height = static_cast<u32>(meta_data.height);
        desc.MipLevels = static_cast<u32>(meta_data.mipLevels);
        desc.ArraySize = array_size;
        desc.Format = meta_data.format;
        desc.SampleDesc = {1, 0};
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = 0;
        desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

        {
            const u32 image_count{static_cast<u32>(cubemaps.GetImageCount())};
            const Image *images{cubemaps.GetImages()};
            utl::vector<D3D11_SUBRESOURCE_DATA> input_data(image_count);
            for (u32 i{0}; i < image_count; ++i)
            {
                input_data[i].pSysMem = images[i].pixels;
                input_data[i].SysMemPitch = static_cast<u32>(images[i].rowPitch);
            }

            hr = device->CreateTexture2D(&desc, input_data.data(), cubemaps_in.GetAddressOf());
            if (FAILED(hr))
            {
                return hr;
            }
        }

        desc.Width = desc.Height = prefiltered_diffuse_cubemap_size;
        desc.MipLevels = 1;
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        desc.MiscFlags = 0;
        hr = device->CreateTexture2D(&desc, nullptr, cubemaps_out.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hr = device->CreateTexture2D(&desc, nullptr, cubemaps_cpu.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }
    };

    ComPtr<ID3D11ComputeShader> shader{};
    hr = device->CreateComputeShader(
        shaders::EnvMapProcessing_PrefilterDiffuseEnvMapCS,
        sizeof(shaders::EnvMapProcessing_PrefilterDiffuseEnvMapCS),
        nullptr,
        shader.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    ComPtr<ID3D11Buffer> constant_buffer{};
    {
        hr = create_constant_buffer(device, constant_buffer.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        ShaderConstants constants{};
        constants.CubeMapInSize = static_cast<u32>(meta_data.width);
        constants.CubeMapOutSize = prefiltered_diffuse_cubemap_size;
        constants.SampleCount = sample_count;
        hr = set_constants(ctx.Get(), constant_buffer.Get(), constants);
        if (FAILED(hr))
        {
            return hr;
        }
    }

    ComPtr<ID3D11SamplerState> linear_sampler{};
    hr = create_linear_sampler(device, linear_sampler.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    reset_d3d11_context(ctx.Get());

    for (u32 i{0}; i < cubemap_count; ++i)
    {
        ComPtr<ID3D11ShaderResourceView> cubemap_in_srv{};
        hr = create_cubemap_srv(
            device,
            meta_data.format,
            i * 6,
            1,
            cubemaps_in.Get(),
            cubemap_in_srv.ReleaseAndGetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        ComPtr<ID3D11UnorderedAccessView> cubemap_out_uav{};
        hr = create_texture_2d_uav(
            device,
            meta_data.format,
            6,
            i * 6,
            0,
            cubemaps_out.Get(),
            cubemap_out_uav.ReleaseAndGetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        const u32 block_size{(prefiltered_diffuse_cubemap_size + 15) >> 4};
        dispatch(
            ctx.Get(),
            cubemap_in_srv.GetAddressOf(),
            cubemap_out_uav.GetAddressOf(),
            constant_buffer.GetAddressOf(),
            linear_sampler.GetAddressOf(),
            shader.Get(),
            {block_size, block_size, 6});
    }

    reset_d3d11_context(ctx.Get());

    return download_texture_2d(
        ctx.Get(),
        prefiltered_diffuse_cubemap_size,
        prefiltered_diffuse_cubemap_size,
        array_size,
        1,
        meta_data.format,
        true,
        cubemaps_out.Get(),
        cubemaps_cpu.Get(),
        prefiltered_diffuse);
}

HRESULT
prefilter_specular(
    ID3D11Device *device,
    const ScratchImage &cubemaps,
    u32 sample_count,
    ScratchImage &prefiltered_specular)
{
    const TexMetadata &meta_data{cubemaps.GetMetadata()};
    const u32 array_size{static_cast<u32>(meta_data.arraySize)};
    const u32 cubemap_count{array_size / 6};
    assert(device && meta_data.IsCubemap() && cubemap_count && !(array_size % 6));
    ComPtr<ID3D11DeviceContext> ctx{};
    device->GetImmediateContext(ctx.GetAddressOf());
    assert(ctx.Get());

    HRESULT hr{S_OK};

    // Upload source cubemaps and create output resources
    ComPtr<ID3D11Texture2D> cubemaps_in{};
    ComPtr<ID3D11Texture2D> cubemaps_out{};
    ComPtr<ID3D11Texture2D> cubemaps_cpu{};
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<u32>(meta_data.width);
        desc.Height = static_cast<u32>(meta_data.height);
        desc.MipLevels = static_cast<u32>(meta_data.mipLevels);
        desc.ArraySize = array_size;
        desc.Format = meta_data.format;
        desc.SampleDesc = {1, 0};
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = 0;
        desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

        {
            const u32 image_count{static_cast<u32>(cubemaps.GetImageCount())};
            const Image *images{cubemaps.GetImages()};
            utl::vector<D3D11_SUBRESOURCE_DATA> input_data(image_count);
            for (u32 i{0}; i < image_count; ++i)
            {
                input_data[i].pSysMem = images[i].pixels;
                input_data[i].SysMemPitch = static_cast<u32>(images[i].rowPitch);
            }

            hr = device->CreateTexture2D(&desc, input_data.data(), cubemaps_in.GetAddressOf());
            if (FAILED(hr))
            {
                return hr;
            }
        }

        desc.Width = desc.Height = prefiltered_specular_cubemap_size;
        desc.MipLevels = roughness_mip_levels; // allocate space for mip maps.
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        desc.MiscFlags = 0;
        hr = device->CreateTexture2D(&desc, nullptr, cubemaps_out.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hr = device->CreateTexture2D(&desc, nullptr, cubemaps_cpu.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }
    }

    ComPtr<ID3D11ComputeShader> shader{};
    hr = device->CreateComputeShader(
        shaders::EnvMapProcessing_PrefilterSpecularEnvMapCS,
        sizeof(shaders::EnvMapProcessing_PrefilterSpecularEnvMapCS),
        nullptr,
        shader.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    ComPtr<ID3D11Buffer> constant_buffer{};
    {
        hr = create_constant_buffer(device, constant_buffer.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }
    }

    ComPtr<ID3D11SamplerState> linear_sampler{};
    hr = create_linear_sampler(device, linear_sampler.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    reset_d3d11_context(ctx.Get());

    for (u32 i{0}; i < cubemap_count; ++i)
    {
        ComPtr<ID3D11ShaderResourceView> cubemap_in_srv{};
        hr = create_cubemap_srv(
            device,
            meta_data.format,
            i * 6,
            static_cast<u32>(meta_data.mipLevels),
            cubemaps_in.Get(),
            cubemap_in_srv.ReleaseAndGetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        // NOTE: Start from mip level 1, because mip 0 is identical to the source and we can copy it
        // instead of filtering it.
        for (u32 mip{1}; mip < roughness_mip_levels; ++mip)
        {
            ComPtr<ID3D11UnorderedAccessView> cubemap_out_uav{};
            hr = create_texture_2d_uav(
                device,
                meta_data.format,
                6,
                i * 6,
                mip,
                cubemaps_out.Get(),
                cubemap_out_uav.ReleaseAndGetAddressOf());
            if (FAILED(hr))
            {
                return hr;
            }

            ShaderConstants constants{};
            constants.CubeMapInSize = static_cast<u32>(meta_data.width);
            constants.CubeMapOutSize = std::max(u32{1}, prefiltered_specular_cubemap_size >> mip);
            constants.SampleCount = sample_count;
            constants.Roughness = mip * (1.f / roughness_mip_levels);
            hr = set_constants(ctx.Get(), constant_buffer.Get(), constants);
            if (FAILED(hr))
            {
                return hr;
            }

            const u32 block_size{std::max(u32{1}, ((prefiltered_specular_cubemap_size >> mip) + 15) >> 4)};
            dispatch(
                ctx.Get(),
                cubemap_in_srv.GetAddressOf(),
                cubemap_out_uav.GetAddressOf(),
                constant_buffer.GetAddressOf(),
                linear_sampler.GetAddressOf(),
                shader.Get(),
                {block_size, block_size, 6});
        }
    }

    reset_d3d11_context(ctx.Get());

    ScratchImage prefiltered_result{};
    hr = download_texture_2d(
        ctx.Get(),
        prefiltered_specular_cubemap_size,
        prefiltered_specular_cubemap_size,
        array_size,
        roughness_mip_levels,
        meta_data.format,
        true,
        cubemaps_out.Get(),
        cubemaps_cpu.Get(),
        prefiltered_result);
    if (FAILED(hr))
    {
        return hr;
    }

    assert(meta_data.width == prefiltered_result.GetMetadata().width);
    // Copy mip 0 from the source cubemap
    for (u32 img_idx{0}; img_idx < array_size; ++img_idx)
    {
        const Image &src{*cubemaps.GetImage(0, img_idx, 0)};
        const Image &dst{*prefiltered_result.GetImage(0, img_idx, 0)};

        memcpy(dst.pixels, src.pixels, src.slicePitch);
    }

    prefiltered_specular = std::move(prefiltered_result);

    return hr;
}

HRESULT
brdf_integration_lut(ID3D11Device *device, u32 sample_count, ScratchImage &brdf_lut)
{
    ComPtr<ID3D11DeviceContext> ctx{};
    device->GetImmediateContext(ctx.GetAddressOf());
    assert(ctx.Get());

    HRESULT hr{S_OK};
    constexpr u32 lut_size{brdf_integration_lut_size};
    constexpr DXGI_FORMAT format{DXGI_FORMAT_R16G16_FLOAT};

    ComPtr<ID3D11Texture2D> output{};
    ComPtr<ID3D11Texture2D> output_cpu{};
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = lut_size;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc = {1, 0};
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        desc.CPUAccessFlags = 0;
        desc.MiscFlags = 0;

        hr = device->CreateTexture2D(&desc, nullptr, output.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hr = device->CreateTexture2D(&desc, nullptr, output_cpu.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }
    }

    ComPtr<ID3D11ComputeShader> shader{};
    hr = device->CreateComputeShader(
        shaders::EnvMapProcessing_ComputeBrdfIntegrationLutCS,
        sizeof(shaders::EnvMapProcessing_ComputeBrdfIntegrationLutCS),
        nullptr,
        shader.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    ComPtr<ID3D11Buffer> constant_buffer{};
    {
        hr = create_constant_buffer(device, constant_buffer.GetAddressOf());
        if (FAILED(hr))
        {
            return hr;
        }

        ShaderConstants constants{};
        constants.CubeMapOutSize = lut_size;
        constants.SampleCount = sample_count;
        hr = set_constants(ctx.Get(), constant_buffer.Get(), constants);
        if (FAILED(hr))
        {
            return hr;
        }
    }

    ComPtr<ID3D11SamplerState> linear_sampler{};
    hr = create_linear_sampler(device, linear_sampler.GetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    reset_d3d11_context(ctx.Get());

    ComPtr<ID3D11UnorderedAccessView> output_uav{};
    hr = create_texture_2d_uav(device, format, 1, 0, 0, output.Get(), output_uav.ReleaseAndGetAddressOf());
    if (FAILED(hr))
    {
        return hr;
    }

    ID3D11ShaderResourceView *srv{nullptr};
    const u32 block_size{(lut_size + 15) >> 4};
    dispatch(
        ctx.Get(),
        &srv,
        output_uav.GetAddressOf(),
        constant_buffer.GetAddressOf(),
        linear_sampler.GetAddressOf(),
        shader.Get(),
        {block_size, block_size, 1});

    reset_d3d11_context(ctx.Get());

    return download_texture_2d(
        ctx.Get(),
        lut_size,
        lut_size,
        1,
        1,
        format,
        false,
        output.Get(),
        output_cpu.Get(),
        brdf_lut);
}
}
#endif

#include "Core/Log.h"
#include "EnvMapProcessing.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"
#include "VulkanCompute.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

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
}

}
