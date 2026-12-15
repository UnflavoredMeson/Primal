// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#if 0
#include "Content/ContentToEngine.h"
#include "ToolsCommon.h"
#include "Utilities/IOStream.h"
#include "Utilities/Math.h"

#include <DirectXTex.h>
#include <dxgi1_6.h>

#include <cstring>
#include <limits>
#include <utility>
#include <vector>

using namespace DirectX;
using namespace Microsoft::WRL;

namespace primal::tools
{

auto is_normal_map(const Image *const image) -> bool;
auto brdf_integration_lut(ID3D11Device *device, u32 sample_count, ScratchImage &brdf_lut) -> HRESULT;
auto prefilter_specular(
    ID3D11Device *device,
    const ScratchImage &cubemaps,
    u32 sample_count,
    ScratchImage &prefiltered_specular) -> HRESULT;
auto prefilter_diffuse(
    ID3D11Device *device,
    const ScratchImage &cubemaps,
    u32 sample_count,
    ScratchImage &prefiltered_diffuse) -> HRESULT;
auto equirectangular_to_cubemap(
    ID3D11Device *device,
    const Image *env_maps,
    u32 env_map_count,
    u32 cubemap_size,
    bool use_prefilter_size,
    bool mirror_cubemap,
    ScratchImage &cubemaps) -> HRESULT;
auto equirectangular_to_cubemap(
    const Image *env_maps,
    u32 env_map_count,
    u32 cubemap_size,
    bool use_prefilter_size,
    bool mirror_cubemap,
    ScratchImage &cubemaps) -> HRESULT;

namespace
{

enum class IblFilter : u32
{
    diffuse = 0,
    specular,
};

enum class ImportError : u32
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
};

enum class TextureDimension : u32
{
    texture_1d,
    texture_2d,
    texture_3d,
    texture_cube
};

struct TextureImportSettings
{
    char *sources;    // string of one or more file paths separated by semi-colons ';'
    u32 source_count; // number of file paths
    u32 dimension;
    u32 mip_levels;
    f32 alpha_threshold;
    u32 prefer_bc7;
    u32 output_format;
    u32 compress;
    u32 cubemap_size;
    u32 mirror_cubemap;
    u32 prefilter_cubemap;
};

struct TextureInfo
{
    u32 width;
    u32 height;
    u32 array_size;
    u32 mip_levels;
    u32 format;
    u32 import_error;
    u32 flags;
};

struct TextureData
{
    static constexpr u32 max_mips{14}; // we support up to 8k textures.
    std::vector<u8> subresource_data;
    std::vector<u8> icon;
    TextureInfo info;
    TextureImportSettings import_settings;
};

struct D3D11Device
{
    ComPtr<ID3D11Device> device;
    std::mutex hw_compression_mutex;
};

std::mutex device_creation_mutex;
utl::vector<D3D11Device> d3d11_devices;

HMODULE dxgi_module{nullptr};
HMODULE d3d11_module{nullptr};

auto get_adapters_by_performance() -> utl::vector<ComPtr<IDXGIAdapter>>
{
    if (!dxgi_module)
    {
        dxgi_module = LoadLibrary(L"dxgi.dll");
        if (!dxgi_module)
        {
            return {};
        }
    }

    using PFN_CreateDXGIFactory1 = HRESULT(WINAPI *)(REFIID, void **);
    const PFN_CreateDXGIFactory1 create_dxgi_factory1{
        reinterpret_cast<PFN_CreateDXGIFactory1>(GetProcAddress(dxgi_module, "CreateDXGIFactory1"))};
    if (!create_dxgi_factory1)
    {
        return {};
    }

    ComPtr<IDXGIFactory7> factory;
    utl::vector<ComPtr<IDXGIAdapter>> adapters;

    if (SUCCEEDED(create_dxgi_factory1(IID_PPV_ARGS(factory.GetAddressOf()))))
    {
        constexpr u32 warp_id{0x1414};

        ComPtr<IDXGIAdapter> adapter;
        for (u32 i{0};
             factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) !=
             DXGI_ERROR_NOT_FOUND;
             ++i)
        {
            if (!adapter)
            {
                continue;
            }

            DXGI_ADAPTER_DESC desc;
            adapter->GetDesc(&desc);

            if (desc.VendorId != warp_id)
            {
                adapters.emplace_back(adapter);
            }

            adapter.Reset();
        }
    }

    return adapters;
}

auto create_device() -> void
{
    if (!d3d11_devices.empty())
    {
        return;
    }

    if (!d3d11_module)
    {
        d3d11_module = LoadLibrary(L"d3d11.dll");
        if (!d3d11_module)
        {
            return;
        }
    }

    const PFN_D3D11_CREATE_DEVICE d3d11_create_device{
        reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(d3d11_module, "D3D11CreateDevice"))};
    if (!d3d11_create_device)
    {
        return;
    }

    u32 create_device_flags{0};
#ifdef _DEBUG
    create_device_flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    utl::vector<ComPtr<IDXGIAdapter>> adapters{get_adapters_by_performance()};
    utl::vector<ComPtr<ID3D11Device>> devices(adapters.size(), nullptr);
    constexpr D3D_FEATURE_LEVEL feature_levels[]{
        D3D_FEATURE_LEVEL_11_1,
    };

    for (u32 i{0}; i < adapters.size(); ++i)
    {
        ID3D11Device **device{&devices[i]};
        D3D_FEATURE_LEVEL feature_level;
        [[maybe_unused]]
        HRESULT hr{d3d11_create_device(
            adapters[i].Get(),
            adapters[i] ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            create_device_flags,
            feature_levels,
            _countof(feature_levels),
            D3D11_SDK_VERSION,
            device,
            &feature_level,
            nullptr)};
        assert(SUCCEEDED(hr));
    }

    for (u32 i{0}; i < devices.size(); ++i)
    {
        // NOTE: we check for valid devices since device creation can fail for adapters that don't support
        //       the requested feature level (D3D_FEATURE_LEVEL_11_0).
        if (devices[i])
        {
            d3d11_devices.emplace_back();
            d3d11_devices.back().device = devices[i];
        }
    }
}

auto try_create_device() -> bool
{
    const std::scoped_lock lock{device_creation_mutex};
    static bool try_once = false;
    if (!try_once)
    {
        try_once = true;
        create_device();
    }

    return d3d11_devices.size() > 0;
}

template <typename T>
auto run_on_gpu(T func) -> bool
{
    if (!try_create_device())
    {
        return false;
    }

    bool wait{true};
    bool result{false};
    while (wait)
    {
        for (u32 i{0}; i < d3d11_devices.size(); ++i)
        {
            if (d3d11_devices[i].hw_compression_mutex.try_lock())
            {
                result = func(d3d11_devices[i].device.Get());
                d3d11_devices[i].hw_compression_mutex.unlock();
                wait = false;
                break;
            }
        }
        if (wait)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }

    return result;
}

constexpr auto set_or_clear_flag(u32 &flags, const u32 flag, const bool set) -> void
{
    if (set)
    {
        flags |= flag;
    }
    else
    {
        flags &= ~flag;
    }
}

constexpr auto get_max_mip_count(u32 width, u32 height, u32 depth) -> u32
{
    u32 mip_levels{1};
    while (width > 1 || height > 1 || depth > 1)
    {
        width >>= 1;
        height >>= 1;
        depth >>= 1;

        ++mip_levels;
    }

    return mip_levels;
}

auto is_hdr(const DXGI_FORMAT format) -> bool
{
    switch (format)
    {
        case DXGI_FORMAT_BC6H_UF16:
        case DXGI_FORMAT_BC6H_SF16:
        case DXGI_FORMAT_R9G9B9E5_SHAREDEXP:
        case DXGI_FORMAT_R10G10B10A2_UINT:
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R32G32B32_FLOAT: return true;
    };

    return false;
}

auto texture_info_from_metadata(const TexMetadata &metadata, TextureInfo &info) -> void
{
    using namespace primal::content;
    const DXGI_FORMAT format{metadata.format};
    info.format = format;
    info.width = static_cast<u32>(metadata.width);
    info.height = static_cast<u32>(metadata.height);
    info.array_size = metadata.IsVolumemap() ? static_cast<u32>(metadata.depth) : static_cast<u32>(metadata.arraySize);
    info.mip_levels = static_cast<u32>(metadata.mipLevels);
    set_or_clear_flag(info.flags, TextureFlags::has_alpha, HasAlpha(format));
    set_or_clear_flag(info.flags, TextureFlags::is_hdr, is_hdr(format));
    set_or_clear_flag(info.flags, TextureFlags::is_premultiplied_alpha, metadata.IsPMAlpha());
    set_or_clear_flag(info.flags, TextureFlags::is_cube_map, metadata.IsCubemap());
    set_or_clear_flag(info.flags, TextureFlags::is_volume_map, metadata.IsVolumemap());
    set_or_clear_flag(info.flags, TextureFlags::is_srgb, IsSRGB(format));
}

auto copy_subresources(const ScratchImage &scratch, TextureData *const data) -> void
{
    const Image *const images{scratch.GetImages()};
    const u32 image_count{static_cast<u32>(scratch.GetImageCount())};
    assert(images && scratch.GetMetadata().mipLevels && scratch.GetMetadata().mipLevels <= TextureData::max_mips);

    u64 subresource_size{0};

    for (u32 i{0}; i < image_count; ++i)
    {
        // 4 x u32 for width, height, rowPitch and slicePitch
        subresource_size += sizeof(u32) * 4 + images[i].slicePitch;
    }

    if (subresource_size > std::numeric_limits<u32>::max())
    {
        // Support up to 4GB per resource.
        data->info.import_error = std::to_underlying(ImportError::max_size_exceeded);
        return;
    }

    data->subresource_data.resize(static_cast<std::size_t>(subresource_size));

    utl::BlobStreamWriter blob{data->subresource_data.data(), data->subresource_data.size()};

    for (u32 i{0}; i < image_count; ++i)
    {
        const Image &image{images[i]};
        blob.write(static_cast<u32>(image.width));
        blob.write(static_cast<u32>(image.height));
        blob.write(static_cast<u32>(image.rowPitch));
        blob.write(static_cast<u32>(image.slicePitch));
        blob.write(image.pixels, image.slicePitch);
    }
}

[[nodiscard]] auto subresource_data_to_images(TextureData *const data) -> utl::vector<Image>
{
    assert(data && !data->subresource_data.empty());
    assert(data->info.mip_levels && data->info.mip_levels <= TextureData::max_mips);
    assert(data->info.array_size);

    const TextureInfo &info{data->info};
    u32 image_count{info.array_size};

    if (info.flags & content::TextureFlags::is_volume_map)
    {
        u32 depth_per_mip_level{info.array_size};
        for (u32 i{1}; i < info.mip_levels; ++i)
        {
            depth_per_mip_level = std::max(depth_per_mip_level >> 1, u32{1});
            image_count += depth_per_mip_level;
        }
    }
    else
    {
        image_count *= info.mip_levels;
    }

    utl::BlobStreamReader blob{data->subresource_data.data()};
    utl::vector<Image> images(image_count);

    for (u32 i{0}; i < image_count; ++i)
    {
        Image image{};
        image.width = blob.read<u32>();
        image.height = blob.read<u32>();
        image.format = static_cast<DXGI_FORMAT>(info.format);
        image.rowPitch = blob.read<u32>();
        image.slicePitch = blob.read<u32>();
        image.pixels = const_cast<u8 *>(blob.position());

        blob.skip(image.slicePitch);

        images[i] = image;
    }

    return images;
}

auto copy_icon(const Image &bc_image, TextureData *const data) -> void
{
    ScratchImage scratch;
    if (FAILED(Decompress(bc_image, DXGI_FORMAT_UNKNOWN, scratch)))
    {
        return;
    }

    assert(scratch.GetImages());
    const Image &image{scratch.GetImages()[0]};

    // 4 x u32 for width, height, rowPitch and slicePitch
    data->icon.resize(sizeof(u32) * 4 + image.slicePitch);

    utl::BlobStreamWriter blob{data->icon.data(), data->icon.size()};
    blob.write(static_cast<u32>(image.width));
    blob.write(static_cast<u32>(image.height));
    blob.write(static_cast<u32>(image.rowPitch));
    blob.write(static_cast<u32>(image.slicePitch));
    blob.write(image.pixels, image.slicePitch);
}

[[nodiscard]] auto load_from_file(TextureData *const data, const char *const file_name) -> ScratchImage
{
    using namespace primal::content;
    assert(::file_exists(file_name));

    if (!::file_exists(file_name))
    {
        data->info.import_error = std::to_underlying(ImportError::file_not_found);
        return {};
    }

    data->info.import_error = std::to_underlying(ImportError::load);

    WIC_FLAGS wic_flags{WIC_FLAGS_NONE};
    TGA_FLAGS tga_flags{TGA_FLAGS_NONE};

    if (data->import_settings.output_format == DXGI_FORMAT_BC4_UNORM ||
        data->import_settings.output_format == DXGI_FORMAT_BC5_UNORM)
    {
        wic_flags |= WIC_FLAGS_IGNORE_SRGB;
        tga_flags |= TGA_FLAGS_IGNORE_SRGB;
    }

    const std::wstring wfile{::to_wstring(file_name)};
    const wchar_t *const file{wfile.c_str()};
    ScratchImage scratch;

    // Try one of WIC formats first (e.g. BMP, JPEG, PNG, etc.).
    wic_flags |= WIC_FLAGS_FORCE_RGB;
    HRESULT hr{LoadFromWICFile(file, wic_flags, nullptr, scratch)};

    // It wasn't a WIC format. Try TGA.
    if (FAILED(hr))
    {
        hr = LoadFromTGAFile(file, tga_flags, nullptr, scratch);
    }

    // It wasn't a TGA either. Try HDR.
    if (FAILED(hr))
    {
        hr = LoadFromHDRFile(file, nullptr, scratch);
        if (SUCCEEDED(hr))
        {
            data->info.flags |= TextureFlags::is_hdr;
        }
    }

    // It wasn't HDR. Try DDS.
    if (FAILED(hr))
    {
        hr = LoadFromDDSFile(file, DDS_FLAGS_FORCE_RGB, nullptr, scratch);
        if (SUCCEEDED(hr))
        {
            data->info.import_error = std::to_underlying(ImportError::decompress);
            ScratchImage mip_scratch;
            hr = Decompress(
                scratch.GetImages(), scratch.GetImageCount(), scratch.GetMetadata(), DXGI_FORMAT_UNKNOWN, mip_scratch);

            if (SUCCEEDED(hr))
            {
                scratch = std::move(mip_scratch);
            }
        }
    }

    if (SUCCEEDED(hr))
    {
        data->info.import_error = std::to_underlying(ImportError::succeeded);
    }

    return scratch;
}

[[nodiscard]] auto generate_mipmaps(const ScratchImage &source, TextureInfo &info, u32 mip_levels, const bool is_3d)
    -> ScratchImage
{
    const TexMetadata &metadata{source.GetMetadata()};
    mip_levels = math::clamp(
        mip_levels,
        u32{0},
        get_max_mip_count(
            static_cast<u32>(metadata.width), static_cast<u32>(metadata.height), static_cast<u32>(metadata.depth)));
    HRESULT hr{S_OK};

    ScratchImage mip_scratch{};

    if (!is_3d)
    {
        hr = GenerateMipMaps(
            source.GetImages(),
            source.GetImageCount(),
            source.GetMetadata(),
            TEX_FILTER_DEFAULT,
            mip_levels,
            mip_scratch);
    }
    else
    {
        hr = GenerateMipMaps3D(
            source.GetImages(),
            source.GetImageCount(),
            source.GetMetadata(),
            TEX_FILTER_DEFAULT,
            mip_levels,
            mip_scratch);
    }

    if (FAILED(hr))
    {
        info.import_error = std::to_underlying(ImportError::mipmap_generation);
        return {};
    }

    return mip_scratch;
}

[[nodiscard]] auto initialize_from_images(TextureData *const data, const utl::vector<Image> &images) -> ScratchImage
{
    assert(data);
    const TextureImportSettings &settings{data->import_settings};

    ScratchImage scratch;
    HRESULT hr{S_OK};
    const u32 array_size{static_cast<u32>(images.size())};

    { // Scope for working scratch
        ScratchImage working_scratch{};

        if (settings.dimension == std::to_underlying(TextureDimension::texture_1d) ||
            settings.dimension == std::to_underlying(TextureDimension::texture_2d))
        {
            const bool allow_1d{settings.dimension == std::to_underlying(TextureDimension::texture_1d)};
            assert(array_size >= 1 && !images.empty());
            hr = working_scratch.InitializeArrayFromImages(images.data(), images.size(), allow_1d);
        }
        else if (settings.dimension == std::to_underlying(TextureDimension::texture_cube))
        {
            const Image &image{images[0]};

            if (math::is_equal(static_cast<f32>(image.width) / static_cast<f32>(image.height), 2.f))
            {
                if (!run_on_gpu(
                        [&](ID3D11Device *device)
                        {
                            hr = equirectangular_to_cubemap(
                                device,
                                images.data(),
                                array_size,
                                settings.cubemap_size,
                                settings.prefilter_cubemap,
                                settings.mirror_cubemap,
                                working_scratch);
                            return SUCCEEDED(hr);
                        }))
                {
                    hr = equirectangular_to_cubemap(
                        images.data(),
                        array_size,
                        settings.cubemap_size,
                        settings.prefilter_cubemap,
                        settings.mirror_cubemap,
                        working_scratch);
                }
            }
            else if (array_size % 6 || image.width != image.height)
            {
                data->info.import_error = std::to_underlying(ImportError::need_six_images);
                return {};
            }
            else
            {
                hr = working_scratch.InitializeCubeFromImages(images.data(), images.size());
            }
        }
        else
        {
            assert(settings.dimension == std::to_underlying(TextureDimension::texture_3d));
            hr = working_scratch.Initialize3DFromImages(images.data(), images.size());
        }

        if (FAILED(hr))
        {
            data->info.import_error = std::to_underlying(ImportError::unknown);
            return {};
        }

        scratch = std::move(working_scratch);
    }

    const bool generate_full_mipchain{
        settings.prefilter_cubemap && settings.dimension == std::to_underlying(TextureDimension::texture_cube)};

    if (settings.mip_levels != 1 || generate_full_mipchain)
    {
        scratch = generate_mipmaps(
            scratch,
            data->info,
            generate_full_mipchain ? 0 : settings.mip_levels,
            settings.dimension == std::to_underlying(TextureDimension::texture_3d));
    }

    return scratch;
}

auto determine_output_format(TextureData *const data, ScratchImage &scratch, const Image *const image) -> DXGI_FORMAT
{
    assert(data && data->import_settings.compress);
    using namespace primal::content;
    DXGI_FORMAT image_format{image->format};
    DXGI_FORMAT output_format{static_cast<DXGI_FORMAT>(data->import_settings.output_format)};

    // Determine the best block compressed format if import settings
    // don't explicitly specify a format.
    if (output_format != DXGI_FORMAT_UNKNOWN)
    {
        goto _done;
    }

    if ((data->info.flags & TextureFlags::is_hdr) || image_format == DXGI_FORMAT_BC6H_UF16 ||
        image_format == DXGI_FORMAT_BC6H_SF16)
    {
        output_format = DXGI_FORMAT_BC6H_UF16;
    }
    // If the source image is gray scale or a single channel block compressed format (BC4),
    // then output format will be BC4.
    else if (
        image_format == DXGI_FORMAT_R8_UNORM || image_format == DXGI_FORMAT_BC4_UNORM ||
        image_format == DXGI_FORMAT_BC4_SNORM)
    {
        output_format = DXGI_FORMAT_BC4_UNORM;
    }
    // Test if the source image is a normal map and if so, use BC5 format for the output.
    else if (is_normal_map(image) || image_format == DXGI_FORMAT_BC5_UNORM || image_format == DXGI_FORMAT_BC5_SNORM)
    {
        data->info.flags |= TextureFlags::is_imported_as_normal_map;
        output_format = DXGI_FORMAT_BC5_UNORM;

        if (IsSRGB(image_format))
        {
            scratch.OverrideFormat(MakeTypelessUNORM(MakeTypeless(image_format)));
        }
    }
    // We exhausted all options. use an (s)RGBA block compressed format.
    else
    {
        if (!IsSRGB(image_format))
        {
            image_format = MakeSRGB(image_format);
            scratch.OverrideFormat(image_format);
        }

        output_format = data->import_settings.prefer_bc7 ? DXGI_FORMAT_BC7_UNORM
                        : scratch.IsAlphaAllOpaque()     ? DXGI_FORMAT_BC1_UNORM
                                                         : DXGI_FORMAT_BC3_UNORM;
    }

_done:
    assert(IsCompressed(output_format));
    if (HasAlpha(output_format))
    {
        data->info.flags |= TextureFlags::has_alpha;
    }

    return IsSRGB(image_format) ? MakeSRGB(output_format) : output_format;
}

auto can_use_gpu(const DXGI_FORMAT format) -> bool
{
    switch (format)
    {
        case DXGI_FORMAT_BC6H_TYPELESS:
        case DXGI_FORMAT_BC6H_UF16:
        case DXGI_FORMAT_BC6H_SF16:
        case DXGI_FORMAT_BC7_TYPELESS:
        case DXGI_FORMAT_BC7_UNORM:
        case DXGI_FORMAT_BC7_UNORM_SRGB:
        {
            return true;
        }
    }

    return false;
}

[[nodiscard]] auto compress_image(TextureData *const data, ScratchImage &scratch) -> ScratchImage
{
    assert(data && data->import_settings.compress && scratch.GetImages());

    const Image *const image{scratch.GetImage(0, 0, 0)};
    if (!image)
    {
        data->info.import_error = std::to_underlying(ImportError::unknown);
        return {};
    }

    const DXGI_FORMAT output_format{determine_output_format(data, scratch, image)};
    HRESULT hr{S_OK};
    ScratchImage bc_scratch;

    if (!(can_use_gpu(output_format) && run_on_gpu(
                                            [&](ID3D11Device *device)
                                            {
                                                hr = Compress(
                                                    device,
                                                    scratch.GetImages(),
                                                    scratch.GetImageCount(),
                                                    scratch.GetMetadata(),
                                                    output_format,
                                                    TEX_COMPRESS_DEFAULT,
                                                    1.f,
                                                    bc_scratch);
                                                return SUCCEEDED(hr);
                                            })))

    {
        hr = Compress(
            scratch.GetImages(),
            scratch.GetImageCount(),
            scratch.GetMetadata(),
            output_format,
            TEX_COMPRESS_PARALLEL,
            data->import_settings.alpha_threshold,
            bc_scratch);
    }

    if (FAILED(hr))
    {
        data->info.import_error = std::to_underlying(ImportError::compress);
        return {};
    }

    return bc_scratch;
}

[[nodiscard]] auto decompress_image(TextureData *const data) -> ScratchImage
{
    using namespace primal::content;
    assert(data->import_settings.compress);
    TextureInfo &info{data->info};
    const DXGI_FORMAT format{static_cast<DXGI_FORMAT>(info.format)};
    assert(IsCompressed(format));
    utl::vector<Image> images = subresource_data_to_images(data);
    const bool is_3d{(info.flags & TextureFlags::is_volume_map) != 0};

    TexMetadata metadata{};
    metadata.width = info.width;
    metadata.height = info.height;
    metadata.depth = is_3d ? info.array_size : 1;
    metadata.arraySize = is_3d ? 1 : info.array_size;
    metadata.mipLevels = info.mip_levels;
    metadata.miscFlags = info.flags & TextureFlags::is_cube_map ? TEX_MISC_TEXTURECUBE : 0;
    metadata.miscFlags2 = info.flags & TextureFlags::is_premultiplied_alpha ? TEX_ALPHA_MODE_PREMULTIPLIED
                          : info.flags & TextureFlags::has_alpha            ? TEX_ALPHA_MODE_STRAIGHT
                                                                            : TEX_ALPHA_MODE_OPAQUE;
    metadata.format = format;
    // TODO: handle 1D textures?
    metadata.dimension = is_3d ? TEX_DIMENSION_TEXTURE3D : TEX_DIMENSION_TEXTURE2D;

    ScratchImage scratch;
    HRESULT hr{Decompress(images.data(), static_cast<size_t>(images.size()), metadata, DXGI_FORMAT_UNKNOWN, scratch)};

    if (FAILED(hr))
    {
        data->info.import_error = std::to_underlying(ImportError::decompress);
        return {};
    }

    return scratch;
}

auto prefilter_ibl(TextureData *const data, const IblFilter filter_type) -> void
{
    assert(data->import_settings.prefilter_cubemap);
    TextureInfo &info{data->info};
    const DXGI_FORMAT format{static_cast<DXGI_FORMAT>(info.format)};
    assert(!IsCompressed(format));
    utl::vector<Image> images = subresource_data_to_images(data);
    assert(!images.empty() && !IsCompressed(images[0].format));
    assert(info.flags & content::TextureFlags::is_cube_map);
    assert(info.width == info.height);
    const u32 cubemap_count{info.array_size / 6};
    assert(info.mip_levels == static_cast<u8>(math::log2(info.width) + 1));

    HRESULT hr{S_OK};

    ScratchImage cubemaps{};
    hr = cubemaps.InitializeCube(format, info.width, info.height, cubemap_count, info.mip_levels);
    if (FAILED(hr))
    {
        info.import_error = std::to_underlying(ImportError::unknown);
        return;
    }

    for (u32 img_idx{0}; img_idx < cubemaps.GetImageCount(); ++img_idx)
    {
        const Image &image{cubemaps.GetImages()[img_idx]};
        assert(image.slicePitch == images[img_idx].slicePitch);
        std::memcpy(image.pixels, images[img_idx].pixels, image.slicePitch);
    }

    constexpr u32 sample_count{1024};

    if (!run_on_gpu(
            [&](ID3D11Device *device)
            {
                hr = filter_type == IblFilter::diffuse ? prefilter_diffuse(device, cubemaps, sample_count, cubemaps)
                                                       : prefilter_specular(device, cubemaps, sample_count, cubemaps);
                return SUCCEEDED(hr);
            }))
    {
        info.import_error = std::to_underlying(ImportError::unknown);
        return;
    }

    if (data->import_settings.compress)
    {
        ScratchImage bc_scratch{compress_image(data, cubemaps)};
        if (data->info.import_error)
        {
            return;
        }

        // Decompress the first image to be used for the icon.
        assert(bc_scratch.GetImages());
        copy_icon(bc_scratch.GetImages()[0], data);

        cubemaps = std::move(bc_scratch);
    }

    copy_subresources(cubemaps, data);
    texture_info_from_metadata(cubemaps.GetMetadata(), data->info);
}

}

auto ShutDownTextureTools() -> void
{
    d3d11_devices.clear();

    if (dxgi_module)
    {
        FreeLibrary(dxgi_module);
        dxgi_module = nullptr;
    }

    if (d3d11_module)
    {
        FreeLibrary(d3d11_module);
        d3d11_module = nullptr;
    }
}

EDITOR_INTERFACE auto PrefilterDiffuseIBL(TextureData *const data) -> void
{
    prefilter_ibl(data, IblFilter::diffuse);
}

EDITOR_INTERFACE auto PrefilterSpecularIBL(TextureData *const data) -> void
{
    prefilter_ibl(data, IblFilter::specular);
}

EDITOR_INTERFACE auto ComputeBrdfIntegrationLut(TextureData *const data) -> void
{
    assert(data);
    constexpr u32 sample_count{1024};
    HRESULT hr{S_OK};
    ScratchImage brdf_lut{};

    if (!run_on_gpu(
            [&](ID3D11Device *device)
            {
                hr = brdf_integration_lut(device, sample_count, brdf_lut);
                return SUCCEEDED(hr);
            }))
    {
        data->info.import_error = std::to_underlying(ImportError::unknown);
        return;
    }

    copy_subresources(brdf_lut, data);
    texture_info_from_metadata(brdf_lut.GetMetadata(), data->info);
}

EDITOR_INTERFACE auto Decompress(TextureData *const data) -> void
{
    ScratchImage const scratch{decompress_image(data)};
    if (!data->info.import_error)
    {
        copy_subresources(scratch, data);
        texture_info_from_metadata(scratch.GetMetadata(), data->info);
    }
}

EDITOR_INTERFACE auto Import(TextureData *const data) -> void
{
    const TextureImportSettings &settings{data->import_settings};
    assert(settings.sources && settings.source_count);

    utl::vector<ScratchImage> scratch_images;
    utl::vector<Image> images;

    u32 width{0};
    u32 height{0};
    DXGI_FORMAT format{};
    utl::vector<std::string> files{::split(settings.sources, ';')};
    assert(files.size() == settings.source_count);

    for (u32 i{0}; i < settings.source_count; ++i)
    {
        scratch_images.emplace_back(load_from_file(data, files[i].c_str()));
        if (data->info.import_error)
        {
            return;
        }

        const ScratchImage &scratch{scratch_images.back()};
        const TexMetadata &metadata{scratch.GetMetadata()};

        if (i == 0)
        {
            width = static_cast<u32>(metadata.width);
            height = static_cast<u32>(metadata.height);
            format = metadata.format;
        }

        // All image sources should have the same size.
        if (width != metadata.width || height != metadata.height)
        {
            data->info.import_error = std::to_underlying(ImportError::size_mismatch);
            return;
        }

        // All image sources should have the same format.
        if (format != metadata.format)
        {
            data->info.import_error = std::to_underlying(ImportError::format_mismatch);
            return;
        }

        const u32 array_size{static_cast<u32>(metadata.arraySize)};
        const u32 depth{static_cast<u32>(metadata.depth)};

        for (u32 array_index{0}; array_index < array_size; ++array_index)
        {
            for (u32 depth_index{0}; depth_index < depth; ++depth_index)
            {
                const Image *image{scratch.GetImage(0, array_index, depth_index)};
                assert(image);

                if (!image)
                {
                    data->info.import_error = std::to_underlying(ImportError::unknown);
                    return;
                }

                if (width != image->width || height != image->height)
                {
                    data->info.import_error = std::to_underlying(ImportError::size_mismatch);
                    return;
                }

                images.emplace_back(*image);
            }
        }
    }

    ScratchImage scratch{initialize_from_images(data, images)};
    if (data->info.import_error)
    {
        return;
    }

    // NOTE: don't compress if it's a cubemap that's going to be prefiltered. Compression is
    //       postponed till after prefiltering is done.
    if (settings.compress && !(scratch.GetMetadata().IsCubemap() && settings.prefilter_cubemap))
    {
        ScratchImage bc_scratch{compress_image(data, scratch)};
        if (data->info.import_error)
        {
            return;
        }

        // Decompress the first image to be used for the icon.
        assert(bc_scratch.GetImages());
        copy_icon(bc_scratch.GetImages()[0], data);

        scratch = std::move(bc_scratch);
    }

    copy_subresources(scratch, data);
    texture_info_from_metadata(scratch.GetMetadata(), data->info);
}
}
#endif

#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "EnvMapProcessing.h"
#include "ImageLoading.h"
#include "TextureImporter.h"
#include "ToolsCommon.h"
#include "VulkanCompute.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if PRIMAL_PLATFORM_WINDOWS
#include <objbase.h>
#endif

import primal.jobs;

using namespace DirectX;

namespace primal::tools
{

auto is_normal_map(const DirectX::Image *const image) -> bool;

namespace
{

[[nodiscard]] auto read_u32(const std::vector<u8> &bytes, size_t &offset) -> std::optional<u32>
{
    if (offset > bytes.size() || bytes.size() - offset < sizeof(u32))
    {
        return std::nullopt;
    }
    const u32 value{
        static_cast<u32>(bytes[offset]) | (static_cast<u32>(bytes[offset + 1]) << 8) |
        (static_cast<u32>(bytes[offset + 2]) << 16) | (static_cast<u32>(bytes[offset + 3]) << 24)};
    offset += sizeof(u32);
    return value;
}

auto append_u32(std::vector<u8> &bytes, const u32 value) -> void
{
    for (u32 shift{}; shift < 32; shift += 8)
    {
        bytes.push_back(static_cast<u8>((value >> shift) & 0xff));
    }
}

[[nodiscard]] auto utf8_to_wide(const std::string_view text) -> std::wstring
{
    std::wstring result;
    for (size_t offset{}; offset < text.size();)
    {
        const u8 first{static_cast<u8>(text[offset])};
        u32 code_point{};
        size_t length{};
        if (first < 0x80)
        {
            code_point = first;
            length = 1;
        }
        else if ((first & 0xe0) == 0xc0)
        {
            code_point = first & 0x1f;
            length = 2;
        }
        else if ((first & 0xf0) == 0xe0)
        {
            code_point = first & 0x0f;
            length = 3;
        }
        else if ((first & 0xf8) == 0xf0)
        {
            code_point = first & 0x07;
            length = 4;
        }
        else
        {
            result.push_back(static_cast<wchar_t>(0xfffd));
            ++offset;
            continue;
        }
        if (length > text.size() - offset)
        {
            result.push_back(static_cast<wchar_t>(0xfffd));
            break;
        }
        bool valid{true};
        for (size_t index{1}; index < length; ++index)
        {
            const u8 continuation{static_cast<u8>(text[offset + index])};
            if ((continuation & 0xc0) != 0x80)
            {
                valid = false;
                break;
            }
            code_point = (code_point << 6) | (continuation & 0x3f);
        }
        if (!valid || code_point > 0x10ffff || (code_point >= 0xd800 && code_point <= 0xdfff))
        {
            result.push_back(static_cast<wchar_t>(0xfffd));
            ++offset;
            continue;
        }
        if constexpr (sizeof(wchar_t) == 2)
        {
            if (code_point > 0xffff)
            {
                code_point -= 0x10000;
                result.push_back(static_cast<wchar_t>(0xd800 + (code_point >> 10)));
                result.push_back(static_cast<wchar_t>(0xdc00 + (code_point & 0x3ff)));
            }
            else
            {
                result.push_back(static_cast<wchar_t>(code_point));
            }
        }
        else
        {
            result.push_back(static_cast<wchar_t>(code_point));
        }
        offset += length;
    }
    return result;
}

[[nodiscard]] auto path_to_wide(const std::filesystem::path &path) -> std::wstring
{
#if PRIMAL_PLATFORM_WINDOWS
    return path.native();
#else
    return utf8_to_wide(path.string());
#endif
}

auto set_or_clear_flag(u32 &flags, const u32 flag, const bool set) -> void
{
    if (set)
    {
        flags |= flag;
    }
    else
    {
        flags &= ~flag;
    }
}

[[nodiscard]] auto get_max_mip_count(u32 width, u32 height, u32 depth) -> u32
{
    u32 count{1};
    while (width > 1 || height > 1 || depth > 1)
    {
        width = std::max(width >> 1, 1u);
        height = std::max(height >> 1, 1u);
        depth = std::max(depth >> 1, 1u);
        ++count;
    }
    return count;
}

[[nodiscard]] auto is_hdr(const DXGI_FORMAT format) -> bool
{
    switch (format)
    {
        case DXGI_FORMAT_BC6H_UF16:
        case DXGI_FORMAT_BC6H_SF16:
        case DXGI_FORMAT_R9G9B9E5_SHAREDEXP:
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R32G32B32_FLOAT: return true;
        default: return false;
    }
}

auto texture_info_from_metadata(const TexMetadata &metadata, TextureInfo &info) -> void
{
    const DXGI_FORMAT format{metadata.format};
    info.width = static_cast<u32>(metadata.width);
    info.height = static_cast<u32>(metadata.height);
    info.array_size = metadata.IsVolumemap() ? static_cast<u32>(metadata.depth) : static_cast<u32>(metadata.arraySize);
    info.mip_levels = static_cast<u32>(metadata.mipLevels);
    info.format = std::to_underlying(format);
    set_or_clear_flag(info.flags, content::TextureFlags::has_alpha, HasAlpha(format));
    set_or_clear_flag(info.flags, content::TextureFlags::is_hdr, is_hdr(format));
    set_or_clear_flag(info.flags, content::TextureFlags::is_premultiplied_alpha, metadata.IsPMAlpha());
    set_or_clear_flag(info.flags, content::TextureFlags::is_cube_map, metadata.IsCubemap());
    set_or_clear_flag(info.flags, content::TextureFlags::is_volume_map, metadata.IsVolumemap());
    set_or_clear_flag(info.flags, content::TextureFlags::is_srgb, IsSRGB(format));
}

auto copy_subresources(const ScratchImage &scratch, TextureData &data) -> void
{
    const Image *const images{scratch.GetImages()};
    if (images == nullptr || scratch.GetImageCount() == 0)
    {
        data.info.import_error = ImportError::unknown;
        return;
    }
    size_t total_size{};
    for (size_t index{}; index < scratch.GetImageCount(); ++index)
    {
        const Image &image{images[index]};
        if (image.width > std::numeric_limits<u32>::max() || image.height > std::numeric_limits<u32>::max() ||
            image.rowPitch > std::numeric_limits<u32>::max() || image.slicePitch > std::numeric_limits<u32>::max() ||
            image.slicePitch > std::numeric_limits<size_t>::max() - sizeof(u32) * 4 - total_size)
        {
            data.info.import_error = ImportError::max_size_exceeded;
            return;
        }
        total_size += sizeof(u32) * 4 + image.slicePitch;
    }
    if (total_size > std::numeric_limits<u32>::max())
    {
        data.info.import_error = ImportError::max_size_exceeded;
        return;
    }
    data.subresource_data.clear();
    data.subresource_data.reserve(total_size);
    for (size_t index{}; index < scratch.GetImageCount(); ++index)
    {
        const Image &image{images[index]};
        append_u32(data.subresource_data, static_cast<u32>(image.width));
        append_u32(data.subresource_data, static_cast<u32>(image.height));
        append_u32(data.subresource_data, static_cast<u32>(image.rowPitch));
        append_u32(data.subresource_data, static_cast<u32>(image.slicePitch));
        data.subresource_data.insert(data.subresource_data.end(), image.pixels, image.pixels + image.slicePitch);
    }
}

[[nodiscard]] auto subresource_images(const TextureData &data) -> std::optional<std::vector<Image>>
{
    std::vector<Image> images;
    size_t offset{};
    while (offset < data.subresource_data.size())
    {
        const std::optional<u32> width{read_u32(data.subresource_data, offset)};
        const std::optional<u32> height{read_u32(data.subresource_data, offset)};
        const std::optional<u32> row_pitch{read_u32(data.subresource_data, offset)};
        const std::optional<u32> slice_pitch{read_u32(data.subresource_data, offset)};
        if (!width || !height || !row_pitch || !slice_pitch || *slice_pitch > data.subresource_data.size() - offset)
        {
            return std::nullopt;
        }
        Image image{};
        image.width = *width;
        image.height = *height;
        image.format = static_cast<DXGI_FORMAT>(data.info.format);
        image.rowPitch = *row_pitch;
        image.slicePitch = *slice_pitch;
        image.pixels = const_cast<u8 *>(data.subresource_data.data() + offset);
        images.push_back(image);
        offset += *slice_pitch;
    }
    if (images.empty())
    {
        return std::nullopt;
    }
    return images;
}

[[nodiscard]] auto scratch_image_from_data(const TextureData &data, ScratchImage &scratch) -> bool
{
    const std::optional<std::vector<Image>> images{subresource_images(data)};
    if (!images || data.info.width == 0 || data.info.height == 0 || data.info.array_size == 0 ||
        data.info.mip_levels == 0 || data.info.array_size > std::numeric_limits<size_t>::max() / data.info.mip_levels ||
        images->size() != size_t{data.info.array_size} * data.info.mip_levels)
    {
        return false;
    }
    TexMetadata metadata{};
    metadata.width = data.info.width;
    metadata.height = data.info.height;
    metadata.depth = 1;
    metadata.arraySize = data.info.array_size;
    metadata.mipLevels = data.info.mip_levels;
    metadata.format = static_cast<DXGI_FORMAT>(data.info.format);
    metadata.dimension = TEX_DIMENSION_TEXTURE2D;
    metadata.miscFlags =
        (data.info.flags & content::TextureFlags::is_cube_map) != 0 ? static_cast<u32>(TEX_MISC_TEXTURECUBE) : 0u;
    metadata.miscFlags2 = (data.info.flags & content::TextureFlags::is_premultiplied_alpha) != 0
                              ? TEX_ALPHA_MODE_PREMULTIPLIED
                          : (data.info.flags & content::TextureFlags::has_alpha) != 0 ? TEX_ALPHA_MODE_STRAIGHT
                                                                                      : TEX_ALPHA_MODE_OPAQUE;
    if (FAILED(scratch.Initialize(metadata)))
    {
        return false;
    }
    for (size_t index{}; index < images->size(); ++index)
    {
        const Image &source{(*images)[index]};
        const Image &destination{scratch.GetImages()[index]};
        if (source.pixels == nullptr || source.width != destination.width || source.height != destination.height ||
            source.format != destination.format || source.rowPitch != destination.rowPitch ||
            source.slicePitch != destination.slicePitch)
        {
            return false;
        }
        std::memcpy(scratch.GetImages()[index].pixels, source.pixels, source.slicePitch);
    }
    return true;
}

auto update_texture_from_scratch(const ScratchImage &scratch, TextureData &data) -> void
{
    data.info.import_error = ImportError::succeeded;
    copy_subresources(scratch, data);
    if (data.info.import_error == ImportError::succeeded)
    {
        texture_info_from_metadata(scratch.GetMetadata(), data.info);
    }
}

auto copy_icon(const Image &compressed, TextureData &data) -> void
{
    ScratchImage scratch;
    if (FAILED(Decompress(compressed, DXGI_FORMAT_UNKNOWN, scratch)) || scratch.GetImageCount() == 0)
    {
        return;
    }
    const Image &image{scratch.GetImages()[0]};
    data.icon.clear();
    data.icon.reserve(sizeof(u32) * 4 + image.slicePitch);
    append_u32(data.icon, static_cast<u32>(image.width));
    append_u32(data.icon, static_cast<u32>(image.height));
    append_u32(data.icon, static_cast<u32>(image.rowPitch));
    append_u32(data.icon, static_cast<u32>(image.slicePitch));
    data.icon.insert(data.icon.end(), image.pixels, image.pixels + image.slicePitch);
}

[[nodiscard]] auto load_from_file(TextureData &data, const std::filesystem::path &path) -> ScratchImage
{
    std::error_code file_error{};
    if (!std::filesystem::is_regular_file(path, file_error))
    {
        data.info.import_error = ImportError::file_not_found;
        log::error(log::Category::content, "Texture source does not exist: {}", path.string());
        return {};
    }

    const bool ignore_srgb{
        data.import_settings.output_format == DXGI_FORMAT_BC4_UNORM ||
        data.import_settings.output_format == DXGI_FORMAT_BC5_UNORM};
    const std::wstring wide_path{path_to_wide(path)};
    ScratchImage scratch;
#if PRIMAL_PLATFORM_WINDOWS
    std::ifstream file_stream{path, std::ios::binary | std::ios::ate};
    std::vector<u8> file_bytes;
    if (file_stream)
    {
        const std::streamoff file_size{file_stream.tellg()};
        if (file_size > 0 && static_cast<u64>(file_size) <= std::vector<u8>{}.max_size())
        {
            file_bytes.resize(static_cast<size_t>(file_size));
            file_stream.seekg(0);
            if (!file_stream.read(
                    reinterpret_cast<char *>(file_bytes.data()), static_cast<std::streamsize>(file_bytes.size())))
            {
                file_bytes.clear();
            }
        }
    }
    WIC_FLAGS wic_flags{WIC_FLAGS_FORCE_RGB};
    if (ignore_srgb)
    {
        wic_flags |= WIC_FLAGS_IGNORE_SRGB;
    }
    HRESULT result{LoadFromWICFile(wide_path.c_str(), wic_flags, nullptr, scratch)};
    if (SUCCEEDED(result) && scratch.GetImageCount() != 0)
    {
        const DXGI_FORMAT current_format{scratch.GetMetadata().format};
        const bool source_is_srgb{!ignore_srgb && is_srgb_file(file_bytes)};
        if (source_is_srgb && !IsSRGB(current_format))
        {
            scratch.OverrideFormat(MakeSRGB(current_format));
        }
        else if (!source_is_srgb && IsSRGB(current_format))
        {
            scratch.OverrideFormat(MakeTypelessUNORM(MakeTypeless(current_format)));
        }
    }
#else
    HRESULT result{load_from_stb_file(path, ignore_srgb, scratch)};
#endif
    if (FAILED(result))
    {
        const TGA_FLAGS tga_flags{ignore_srgb ? TGA_FLAGS_IGNORE_SRGB : TGA_FLAGS_NONE};
        result = LoadFromTGAFile(wide_path.c_str(), tga_flags, nullptr, scratch);
    }
    if (FAILED(result))
    {
        result = LoadFromHDRFile(wide_path.c_str(), nullptr, scratch);
    }
    if (FAILED(result))
    {
        result = LoadFromDDSFile(wide_path.c_str(), DDS_FLAGS_FORCE_RGB, nullptr, scratch);
        if (SUCCEEDED(result) && IsCompressed(scratch.GetMetadata().format))
        {
            ScratchImage decompressed;
            result = Decompress(
                scratch.GetImages(), scratch.GetImageCount(), scratch.GetMetadata(), DXGI_FORMAT_UNKNOWN, decompressed);
            if (SUCCEEDED(result))
            {
                scratch = std::move(decompressed);
            }
        }
    }
    if (FAILED(result))
    {
        data.info.import_error = ImportError::load;
        log::error(log::Category::content, "Unable to decode texture source: {}", path.string());
        return {};
    }
    data.info.import_error = ImportError::succeeded;
    return scratch;
}

[[nodiscard]] auto generate_mipmaps(const ScratchImage &source, TextureData &data, const u32 requested_levels)
    -> ScratchImage
{
    const TexMetadata &metadata{source.GetMetadata()};
    const u32 level_count{std::min(
        requested_levels,
        get_max_mip_count(
            static_cast<u32>(metadata.width), static_cast<u32>(metadata.height), static_cast<u32>(metadata.depth)))};
    ScratchImage result;
    const HRESULT status{
        metadata.IsVolumemap()
            ? GenerateMipMaps3D(
                  source.GetImages(), source.GetImageCount(), metadata, TEX_FILTER_DEFAULT, level_count, result)
            : GenerateMipMaps(
                  source.GetImages(), source.GetImageCount(), metadata, TEX_FILTER_DEFAULT, level_count, result)};
    if (FAILED(status))
    {
        data.info.import_error = ImportError::mipmap_generation;
    }
    return result;
}

[[nodiscard]] auto initialize_from_images(TextureData &data, const std::vector<Image> &images) -> ScratchImage
{
    if (images.empty())
    {
        data.info.import_error = ImportError::load;
        return {};
    }
    ScratchImage result;
    HRESULT status{E_FAIL};
    const u32 dimension{data.import_settings.dimension};
    if (dimension == TextureDimension::texture_1d || dimension == TextureDimension::texture_2d)
    {
        status =
            result.InitializeArrayFromImages(images.data(), images.size(), dimension == TextureDimension::texture_1d);
    }
    else if (dimension == TextureDimension::texture_cube)
    {
        const Image &image{images.front()};
        if (image.height != 0 && image.width == image.height * 2)
        {
            auto cubemaps{ibl::equirectangular_to_cubemap(
                images,
                data.import_settings.cubemap_size,
                data.import_settings.prefilter_cubemap != 0,
                data.import_settings.mirror_cubemap != 0)};
            if (!cubemaps)
            {
                cubemaps = ibl::equirectangular_to_cubemap_cpu(
                    images,
                    data.import_settings.cubemap_size,
                    data.import_settings.prefilter_cubemap != 0,
                    data.import_settings.mirror_cubemap != 0);
            }
            if (cubemaps)
            {
                result = std::move(*cubemaps);
                status = S_OK;
            }
        }
        else if (images.size() % 6 != 0 || image.width != image.height)
        {
            data.info.import_error = ImportError::need_six_images;
            return {};
        }
        else
        {
            status = result.InitializeCubeFromImages(images.data(), images.size());
        }
    }
    else if (dimension == TextureDimension::texture_3d)
    {
        status = result.Initialize3DFromImages(images.data(), images.size());
    }
    if (FAILED(status))
    {
        data.info.import_error = ImportError::unknown;
        return {};
    }

    const bool needs_full_chain{
        data.import_settings.prefilter_cubemap != 0 && dimension == TextureDimension::texture_cube};
    if (data.import_settings.mip_levels != 1 || needs_full_chain)
    {
        const u32 mip_levels{needs_full_chain ? 0 : data.import_settings.mip_levels};
        result = generate_mipmaps(result, data, mip_levels);
    }
    return result;
}

[[nodiscard]] auto determine_output_format(TextureData &data, ScratchImage &source, const Image &image) -> DXGI_FORMAT
{
    DXGI_FORMAT format{static_cast<DXGI_FORMAT>(data.import_settings.output_format)};
    if (format != DXGI_FORMAT_UNKNOWN)
    {
        if (format == DXGI_FORMAT_BC5_UNORM || format == DXGI_FORMAT_BC5_SNORM)
        {
            data.info.flags |= content::TextureFlags::is_imported_as_normal_map;
        }
        return format;
    }

    const DXGI_FORMAT source_format{image.format};
    if ((data.info.flags & content::TextureFlags::is_hdr) != 0 || is_hdr(source_format))
    {
        format = DXGI_FORMAT_BC6H_UF16;
    }
    else if (
        source_format == DXGI_FORMAT_R8_UNORM || source_format == DXGI_FORMAT_BC4_UNORM ||
        source_format == DXGI_FORMAT_BC4_SNORM)
    {
        format = DXGI_FORMAT_BC4_UNORM;
    }
    else if (source_format == DXGI_FORMAT_BC5_UNORM || source_format == DXGI_FORMAT_BC5_SNORM || is_normal_map(&image))
    {
        format = DXGI_FORMAT_BC5_UNORM;
        data.info.flags |= content::TextureFlags::is_imported_as_normal_map;
        if (IsSRGB(source_format))
        {
            source.OverrideFormat(MakeTypelessUNORM(MakeTypeless(source_format)));
        }
    }
    else
    {
        format = data.import_settings.prefer_bc7 != 0 ? DXGI_FORMAT_BC7_UNORM
                 : source.IsAlphaAllOpaque()          ? DXGI_FORMAT_BC1_UNORM
                                                      : DXGI_FORMAT_BC3_UNORM;
        if (IsSRGB(source_format))
        {
            format = MakeSRGB(format);
        }
    }
    return format;
}

[[nodiscard]] auto compress_image(TextureData &data, ScratchImage &source) -> ScratchImage
{
    if (source.GetImages() == nullptr || source.GetImageCount() == 0)
    {
        data.info.import_error = ImportError::unknown;
        return {};
    }
    const DXGI_FORMAT output_format{determine_output_format(data, source, source.GetImages()[0])};
    TexMetadata metadata{source.GetMetadata()};
    metadata.format = output_format;
    ScratchImage result;
    HRESULT status{result.Initialize(metadata)};
    for (size_t index{}; SUCCEEDED(status) && index < source.GetImageCount(); ++index)
    {
        ScratchImage compressed;
        status = compress_strips(source.GetImages()[index], output_format, compressed);
        if (SUCCEEDED(status))
        {
            const Image &compressed_image{compressed.GetImages()[0]};
            const Image &destination{result.GetImages()[index]};
            if (compressed_image.slicePitch != destination.slicePitch)
            {
                status = E_FAIL;
            }
            else
            {
                std::memcpy(destination.pixels, compressed_image.pixels, destination.slicePitch);
            }
        }
    }
    if (FAILED(status))
    {
        data.info.import_error = ImportError::compress;
        log::error(log::Category::content, "DirectXTex failed to compress the texture (HRESULT {}).", status);
        return {};
    }
    return result;
}

}

auto compress_strips(const Image &source, const DXGI_FORMAT format, ScratchImage &destination) -> HRESULT
{
    destination.Release();
    const HRESULT status{destination.Initialize2D(format, source.width, source.height, 1, 1)};
    if (FAILED(status))
    {
        return status;
    }
    const Image &compressed{*destination.GetImage(0, 0, 0)};
    const u32 height{static_cast<u32>(source.height)};
    const u32 strip_count{std::max((height + compression_strip_height - 1) / compression_strip_height, 1u)};
    std::atomic<HRESULT> result{S_OK};
    jobs::parallel_for(
        strip_count,
        1,
        [&](const u32 begin, const u32 end)
        {
            for (u32 strip{begin}; strip < end; ++strip)
            {
                const u32 first_row{strip * compression_strip_height};
                const u32 rows{std::min(compression_strip_height, height - first_row)};
                Image source_strip{source};
                source_strip.height = rows;
                source_strip.slicePitch = source.rowPitch * rows;
                source_strip.pixels = source.pixels + source.rowPitch * first_row;
                ScratchImage compressed_strip;
                const HRESULT strip_status{
                    Compress(source_strip, format, TEX_COMPRESS_BC7_QUICK, 0.5f, compressed_strip)};
                if (FAILED(strip_status))
                {
                    result.store(strip_status);
                    return;
                }
                const Image &strip_image{*compressed_strip.GetImage(0, 0, 0)};
                std::memcpy(
                    compressed.pixels + compressed.rowPitch * (first_row / 4),
                    strip_image.pixels,
                    strip_image.slicePitch);
            }
        });
    return result.load();
}

auto import_texture(TextureData &data) -> void
{
    data.info = {};
    data.subresource_data.clear();
    data.icon.clear();
    const TextureImportSettings &settings{data.import_settings};
    if (settings.sources.empty())
    {
        data.info.import_error = ImportError::load;
        return;
    }

    std::vector<ScratchImage> loaded_images;
    std::vector<Image> images;
    u32 width{};
    u32 height{};
    DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};
    for (size_t index{}; index < settings.sources.size(); ++index)
    {
        loaded_images.emplace_back(load_from_file(data, settings.sources[index]));
        if (data.info.import_error != ImportError::succeeded)
        {
            return;
        }
        const ScratchImage &loaded{loaded_images.back()};
        const TexMetadata &metadata{loaded.GetMetadata()};
        if (index == 0)
        {
            width = static_cast<u32>(metadata.width);
            height = static_cast<u32>(metadata.height);
            format = metadata.format;
        }
        else if (width != metadata.width || height != metadata.height)
        {
            data.info.import_error = ImportError::size_mismatch;
            return;
        }
        else if (format != metadata.format)
        {
            data.info.import_error = ImportError::format_mismatch;
            return;
        }
        for (size_t item{}; item < metadata.arraySize; ++item)
        {
            for (size_t depth{}; depth < metadata.depth; ++depth)
            {
                const Image *const image{loaded.GetImage(0, item, depth)};
                if (image == nullptr)
                {
                    data.info.import_error = ImportError::unknown;
                    return;
                }
                images.push_back(*image);
            }
        }
    }

    ScratchImage scratch{initialize_from_images(data, images)};
    if (data.info.import_error != ImportError::succeeded || scratch.GetImages() == nullptr)
    {
        return;
    }
    if (settings.compress != 0 && (!scratch.GetMetadata().IsCubemap() || settings.prefilter_cubemap == 0))
    {
        ScratchImage compressed{compress_image(data, scratch)};
        if (data.info.import_error != ImportError::succeeded)
        {
            return;
        }
        if (compressed.GetImages() != nullptr)
        {
            copy_icon(compressed.GetImages()[0], data);
        }
        scratch = std::move(compressed);
    }
    copy_subresources(scratch, data);
    if (data.info.import_error == ImportError::succeeded)
    {
        texture_info_from_metadata(scratch.GetMetadata(), data.info);
    }
}

auto decompress(TextureData &data) -> void
{
    const std::optional<std::vector<Image>> images{subresource_images(data)};
    const bool is_volume{(data.info.flags & content::TextureFlags::is_volume_map) != 0};
    if (!images || !IsCompressed(static_cast<DXGI_FORMAT>(data.info.format)))
    {
        data.info.import_error = ImportError::decompress;
        return;
    }
    TexMetadata metadata{};
    metadata.width = data.info.width;
    metadata.height = data.info.height;
    metadata.depth = is_volume ? data.info.array_size : 1;
    metadata.arraySize = is_volume ? 1 : data.info.array_size;
    metadata.mipLevels = data.info.mip_levels;
    metadata.miscFlags =
        (data.info.flags & content::TextureFlags::is_cube_map) != 0 ? static_cast<u32>(TEX_MISC_TEXTURECUBE) : 0u;
    metadata.miscFlags2 = (data.info.flags & content::TextureFlags::is_premultiplied_alpha) != 0
                              ? TEX_ALPHA_MODE_PREMULTIPLIED
                          : (data.info.flags & content::TextureFlags::has_alpha) != 0 ? TEX_ALPHA_MODE_STRAIGHT
                                                                                      : TEX_ALPHA_MODE_OPAQUE;
    metadata.format = static_cast<DXGI_FORMAT>(data.info.format);
    metadata.dimension = is_volume ? TEX_DIMENSION_TEXTURE3D : TEX_DIMENSION_TEXTURE2D;
    ScratchImage result;
    const HRESULT status{Decompress(images->data(), images->size(), metadata, DXGI_FORMAT_UNKNOWN, result)};
    if (FAILED(status))
    {
        data.info.import_error = ImportError::decompress;
        return;
    }
    data.info.import_error = ImportError::succeeded;
    data.info.flags &= ~content::TextureFlags::is_imported_as_normal_map;
    copy_subresources(result, data);
    if (data.info.import_error == ImportError::succeeded)
    {
        texture_info_from_metadata(result.GetMetadata(), data.info);
    }
}

auto prefilter_diffuse_ibl(TextureData &data) -> void
{
    data.info.import_error = ImportError::unknown;
    ScratchImage source;
    if (!scratch_image_from_data(data, source))
    {
        log::error(log::Category::content, "Diffuse IBL prefiltering received invalid texture subresources");
        return;
    }
    const auto result{ibl::prefilter_diffuse(source, 1024)};
    if (!result)
    {
        log::error(
            log::Category::content,
            "Diffuse IBL prefiltering failed with error {}",
            std::to_underlying(result.error()));
        return;
    }
    update_texture_from_scratch(*result, data);
}

auto prefilter_specular_ibl(TextureData &data) -> void
{
    data.info.import_error = ImportError::unknown;
    ScratchImage source;
    if (!scratch_image_from_data(data, source))
    {
        log::error(log::Category::content, "Specular IBL prefiltering received invalid texture subresources");
        return;
    }
    const auto result{ibl::prefilter_specular(source, 1024)};
    if (!result)
    {
        log::error(
            log::Category::content,
            "Specular IBL prefiltering failed with error {}",
            std::to_underlying(result.error()));
        return;
    }
    update_texture_from_scratch(*result, data);
}

auto compute_brdf_integration_lut(TextureData &data) -> void
{
    data.info.import_error = ImportError::unknown;
    const auto result{ibl::brdf_integration_lut(1024)};
    if (!result)
    {
        log::error(log::Category::content, "BRDF integration failed with error {}", std::to_underlying(result.error()));
        return;
    }
    update_texture_from_scratch(*result, data);
}
}
