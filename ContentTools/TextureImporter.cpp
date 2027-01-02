// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported to the cross-platform ContentTools by Charles Smith (2026).
#include "TextureImporter.h"

#include "Common/PlatformDetection.h"
#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "EnvMapProcessing.h"
#include "ImageLoading.h"
#include "ToolsCommon.h"

#include <DirectXTex.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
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
        (data.info.flags & content::TextureFlags::is_cube_map) != 0 ? std::to_underlying(TEX_MISC_TEXTURECUBE) : 0u;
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
        log::error(log::Category::content, "Texture source does not exist: {}", path_utf8(path));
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
        log::error(log::Category::content, "Unable to decode texture source: {}", path_utf8(path));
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
        status =
            compress_strips(source.GetImages()[index], output_format, compressed, data.import_settings.alpha_threshold);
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

auto compress_strips(
    const Image &source,
    const DXGI_FORMAT format,
    ScratchImage &destination,
    const f32 alpha_threshold) -> HRESULT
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
                    Compress(source_strip, format, TEX_COMPRESS_BC7_QUICK, alpha_threshold, compressed_strip)};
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
    initialize_com_on_this_thread();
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
        (data.info.flags & content::TextureFlags::is_cube_map) != 0 ? std::to_underlying(TEX_MISC_TEXTURECUBE) : 0u;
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
    copy_subresources(result, data);
    if (data.info.import_error == ImportError::succeeded)
    {
        texture_info_from_metadata(result.GetMetadata(), data.info);
    }
}

[[nodiscard]] auto prefilter_error(const ibl::IblError error) -> u32
{
    return error == ibl::IblError::no_device ? ImportError::no_device : ImportError::unknown;
}

auto finish_prefiltered_texture(TextureData &data, ScratchImage &result) -> void
{
    texture_info_from_metadata(result.GetMetadata(), data.info);
    data.info.import_error = ImportError::succeeded;
    if (data.import_settings.compress != 0)
    {
        ScratchImage compressed{compress_image(data, result)};
        if (data.info.import_error != ImportError::succeeded)
        {
            return;
        }
        if (compressed.GetImages() != nullptr)
        {
            copy_icon(compressed.GetImages()[0], data);
            result = std::move(compressed);
        }
    }
    update_texture_from_scratch(result, data);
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
    auto result{ibl::prefilter_diffuse(source, 1024)};
    if (!result)
    {
        log::error(
            log::Category::content,
            "Diffuse IBL prefiltering failed with error {}",
            std::to_underlying(result.error()));
        data.info.import_error = prefilter_error(result.error());
        return;
    }
    ScratchImage filtered{std::move(*result)};
    finish_prefiltered_texture(data, filtered);
}

namespace
{

// The specular map has one size, for faces of every size.
[[nodiscard]] auto resize_for_specular_map(ScratchImage &cubemaps) -> bool
{
    if (cubemaps.GetMetadata().width == ibl::specular_cubemap_size)
    {
        return true;
    }
    ScratchImage resized;
    ScratchImage with_mips;
    if (FAILED(Resize(
            cubemaps.GetImages(),
            cubemaps.GetImageCount(),
            cubemaps.GetMetadata(),
            ibl::specular_cubemap_size,
            ibl::specular_cubemap_size,
            TEX_FILTER_DEFAULT,
            resized)) ||
        FAILED(GenerateMipMaps(
            resized.GetImages(), resized.GetImageCount(), resized.GetMetadata(), TEX_FILTER_DEFAULT, 0, with_mips)))
    {
        return false;
    }
    cubemaps = std::move(with_mips);
    return true;
}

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
    if (!resize_for_specular_map(source))
    {
        log::error(log::Category::content, "The faces of an environment map can't be resized for prefiltering");
        return;
    }
    auto result{ibl::prefilter_specular(source, 1024)};
    if (!result)
    {
        log::error(
            log::Category::content,
            "Specular IBL prefiltering failed with error {}",
            std::to_underlying(result.error()));
        data.info.import_error = prefilter_error(result.error());
        return;
    }
    ScratchImage filtered{std::move(*result)};
    finish_prefiltered_texture(data, filtered);
}

auto compute_brdf_integration_lut(TextureData &data) -> void
{
    data.info.import_error = ImportError::unknown;
    const auto result{ibl::brdf_integration_lut(1024)};
    if (!result)
    {
        log::error(log::Category::content, "BRDF integration failed with error {}", std::to_underlying(result.error()));
        data.info.import_error = prefilter_error(result.error());
        return;
    }
    update_texture_from_scratch(*result, data);
}
}
