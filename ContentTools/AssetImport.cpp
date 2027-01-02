// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "AssetImport.h"

#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "EnginePacking.h"
#include "EnvMapProcessing.h"
#include "FbxImporter.h"
#include "ImageLoading.h"
#include "TextureImporter.h"
#include "ToolsCommon.h"

#include <DirectXTex.h>

#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace primal::tools
{
namespace
{

auto write_u32(std::vector<u8> &bytes, const u32 value) -> void
{
    for (u32 shift{}; shift < 32; shift += 8)
    {
        bytes.push_back(static_cast<u8>((value >> shift) & 0xff));
    }
}

[[nodiscard]] auto read_u32(const std::span<const u8> bytes, size_t &offset) -> std::optional<u32>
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

[[nodiscard]] auto convert_texture_format(TextureData &data, const DXGI_FORMAT format, const f32 alpha_threshold)
    -> bool
{
    const TextureInfo &info{data.info};
    DirectX::TexMetadata metadata{};
    metadata.width = info.width;
    metadata.height = info.height;
    const bool is_volume{(info.flags & content::TextureFlags::is_volume_map) != 0};
    metadata.depth = is_volume ? info.array_size : 1;
    metadata.arraySize = is_volume ? 1 : info.array_size;
    metadata.mipLevels = info.mip_levels;
    metadata.format = static_cast<DXGI_FORMAT>(info.format);
    metadata.dimension = is_volume ? DirectX::TEX_DIMENSION_TEXTURE3D : DirectX::TEX_DIMENSION_TEXTURE2D;
    metadata.miscFlags =
        (info.flags & content::TextureFlags::is_cube_map) != 0 ? std::to_underlying(DirectX::TEX_MISC_TEXTURECUBE) : 0u;

    DirectX::ScratchImage source;
    // The loop below checks that the data has as many images.
    if (FAILED(source.Initialize(metadata)))
    {
        log::error(log::Category::content, "Could not prepare texture data for format conversion.");
        return false;
    }

    size_t offset{};
    for (size_t index{}; index < source.GetImageCount(); ++index)
    {
        const auto width{read_u32(data.subresource_data, offset)};
        const auto height{read_u32(data.subresource_data, offset)};
        const auto row_pitch{read_u32(data.subresource_data, offset)};
        const auto slice_pitch{read_u32(data.subresource_data, offset)};
        const DirectX::Image &destination{source.GetImages()[index]};
        if (!width || !height || !row_pitch || !slice_pitch || *slice_pitch > data.subresource_data.size() - offset ||
            *width != destination.width || *height != destination.height || *row_pitch != destination.rowPitch ||
            *slice_pitch != destination.slicePitch)
        {
            log::error(log::Category::content, "Texture data is invalid for format conversion.");
            return false;
        }
        std::memcpy(destination.pixels, data.subresource_data.data() + offset, *slice_pitch);
        offset += *slice_pitch;
    }
    if (offset != data.subresource_data.size())
    {
        log::error(log::Category::content, "Texture data has trailing bytes before format conversion.");
        return false;
    }

    DirectX::ScratchImage converted;
    const HRESULT status{DirectX::Convert(
        source.GetImages(),
        source.GetImageCount(),
        source.GetMetadata(),
        format,
        DirectX::TEX_FILTER_DEFAULT,
        alpha_threshold,
        converted)};
    if (FAILED(status))
    {
        log::error(log::Category::content, "DirectXTex could not convert the texture format (HRESULT {}).", status);
        return false;
    }

    data.subresource_data.clear();
    for (size_t index{}; index < converted.GetImageCount(); ++index)
    {
        const DirectX::Image &image{converted.GetImages()[index]};
        if (image.width > std::numeric_limits<u32>::max() || image.height > std::numeric_limits<u32>::max() ||
            image.rowPitch > std::numeric_limits<u32>::max() || image.slicePitch > std::numeric_limits<u32>::max())
        {
            log::error(log::Category::content, "Converted texture dimensions exceed the engine format limits.");
            return false;
        }
        write_u32(data.subresource_data, static_cast<u32>(image.width));
        write_u32(data.subresource_data, static_cast<u32>(image.height));
        write_u32(data.subresource_data, static_cast<u32>(image.rowPitch));
        write_u32(data.subresource_data, static_cast<u32>(image.slicePitch));
        data.subresource_data.insert(data.subresource_data.end(), image.pixels, image.pixels + image.slicePitch);
    }
    const DirectX::TexMetadata &converted_metadata{converted.GetMetadata()};
    data.info.format = std::to_underlying(converted_metadata.format);
    if (converted_metadata.format == DXGI_FORMAT_R16G16B16A16_FLOAT ||
        converted_metadata.format == DXGI_FORMAT_R32G32B32A32_FLOAT)
    {
        data.info.flags |= content::TextureFlags::is_hdr;
    }
    else
    {
        data.info.flags &= ~content::TextureFlags::is_hdr;
    }
    if (DirectX::IsSRGB(converted_metadata.format))
    {
        data.info.flags |= content::TextureFlags::is_srgb;
    }
    else
    {
        data.info.flags &= ~content::TextureFlags::is_srgb;
    }
    return true;
}

[[nodiscard]] auto is_srgb_source(const std::filesystem::path &path) -> bool
{
    std::ifstream input{path, std::ios::binary};
    if (!input)
    {
        return false;
    }
    const std::vector<u8> bytes{std::istreambuf_iterator<char>{input}, {}};
    return is_srgb_file(bytes);
}

[[nodiscard]] auto selected_output_format(const ImageSettings &settings) -> DXGI_FORMAT
{
    DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};
    switch (settings.format)
    {
        case TextureFormat::automatic:
            if (settings.normal_map)
            {
                format = DXGI_FORMAT_BC5_UNORM;
            }
            else if (settings.color_space == ColorSpace::linear)
            {
                format = DXGI_FORMAT_BC7_UNORM;
            }
            else if (settings.color_space == ColorSpace::srgb)
            {
                format = DXGI_FORMAT_BC7_UNORM_SRGB;
            }
            break;
        case TextureFormat::bc1: format = DXGI_FORMAT_BC1_UNORM; break;
        case TextureFormat::bc3: format = DXGI_FORMAT_BC3_UNORM; break;
        case TextureFormat::bc4: format = DXGI_FORMAT_BC4_UNORM; break;
        case TextureFormat::bc5: format = DXGI_FORMAT_BC5_UNORM; break;
        case TextureFormat::bc6h: format = DXGI_FORMAT_BC6H_UF16; break;
        case TextureFormat::bc7: format = DXGI_FORMAT_BC7_UNORM; break;
        case TextureFormat::rgba8: format = DXGI_FORMAT_R8G8B8A8_UNORM; break;
        case TextureFormat::rgba16f: format = DXGI_FORMAT_R16G16B16A16_FLOAT; break;
        case TextureFormat::rgba32f: format = DXGI_FORMAT_R32G32B32A32_FLOAT; break;
    }

    if (settings.color_space == ColorSpace::srgb && format != DXGI_FORMAT_UNKNOWN)
    {
        return DirectX::MakeSRGB(format);
    }
    if (settings.color_space == ColorSpace::linear && DirectX::IsSRGB(format))
    {
        return DirectX::MakeTypelessUNORM(DirectX::MakeTypeless(format));
    }
    if (settings.color_space == ColorSpace::automatic && settings.format != TextureFormat::automatic &&
        (settings.format == TextureFormat::bc1 || settings.format == TextureFormat::bc3 ||
         settings.format == TextureFormat::bc7 || settings.format == TextureFormat::rgba8) &&
        is_srgb_source(settings.sources.front()))
    {
        return DirectX::MakeSRGB(format);
    }
    return format;
}

[[nodiscard]] auto to_asset_import_error(const u32 error) -> AssetImportError
{
    switch (error)
    {
        case ImportError::file_not_found: return AssetImportError::missing_source;
        case ImportError::load: return AssetImportError::bad_source;
        case ImportError::size_mismatch: return AssetImportError::different_sizes;
        case ImportError::format_mismatch: return AssetImportError::different_formats;
        case ImportError::need_six_images: return AssetImportError::needs_six_images;
        case ImportError::max_size_exceeded: return AssetImportError::too_large;
        case ImportError::no_device: return AssetImportError::no_gpu;
        default: return AssetImportError::processing;
    }
}

[[nodiscard]] auto to_dimension(const TextureShape shape) -> u32
{
    switch (shape)
    {
        case TextureShape::flat: return TextureDimension::texture_2d;
        case TextureShape::volume: return TextureDimension::texture_3d;
        case TextureShape::cube: return TextureDimension::texture_cube;
    }
    return TextureDimension::texture_2d;
}

// Reads the sources of the data's settings.
[[nodiscard]] auto load_texture(TextureData &data) -> std::expected<void, AssetImportError>
{
    import_texture(data);
    if (data.info.import_error != ImportError::succeeded)
    {
        log::error(
            log::Category::content,
            "Could not import texture '{}': error {}.",
            path_utf8(data.import_settings.sources.front()),
            data.info.import_error);
        return std::unexpected{to_asset_import_error(data.info.import_error)};
    }
    return {};
}

// `name` is for the log.
[[nodiscard]] auto pack_texture(const TextureData &data, const std::string_view name)
    -> std::expected<std::vector<u8>, AssetImportError>
{
    if (data.info.import_error != ImportError::succeeded)
    {
        log::error(log::Category::content, "Texture processing failed for '{}'.", name);
        return std::unexpected{to_asset_import_error(data.info.import_error)};
    }
    std::vector<u8> bytes{pack_texture_for_engine(data)};
    if (bytes.empty())
    {
        log::error(log::Category::content, "Texture packing produced no data for '{}'.", name);
        return std::unexpected{AssetImportError::processing};
    }
    return bytes;
}

[[nodiscard]] auto load_scene(
    const std::filesystem::path &source,
    const GeometryImportSettings &settings,
    Progression *const progress) -> std::expected<Scene, AssetImportError>
{
    auto scene{load_fbx(source, settings, progress)};
    if (scene)
    {
        return *std::move(scene);
    }
    log::error(
        log::Category::content,
        "Could not load FBX '{}': error {}.",
        path_utf8(source),
        std::to_underlying(scene.error()));
    switch (scene.error())
    {
        case FbxImportError::file_not_found: return std::unexpected{AssetImportError::missing_source};
        case FbxImportError::no_meshes: return std::unexpected{AssetImportError::no_meshes};
        case FbxImportError::bad_file: break;
    }
    return std::unexpected{AssetImportError::bad_source};
}

}

auto import_image(const ImageSettings &settings) -> std::expected<std::vector<u8>, AssetImportError>
{
    if (settings.sources.empty())
    {
        log::error(log::Category::content, "A texture import has no source.");
        return std::unexpected{AssetImportError::missing_source};
    }
    TextureData data{};
    data.import_settings.sources = settings.sources;
    data.import_settings.dimension = to_dimension(settings.shape);
    data.import_settings.cubemap_size = settings.cubemap_size;
    data.import_settings.mirror_cubemap = static_cast<u32>(settings.mirror_cubemap);
    data.import_settings.mip_levels = settings.mip_levels;
    data.import_settings.alpha_threshold = settings.alpha_threshold;

    const DXGI_FORMAT requested_format{selected_output_format(settings)};
    if (requested_format == DXGI_FORMAT_UNKNOWN || DirectX::IsCompressed(requested_format))
    {
        data.import_settings.output_format = std::to_underlying(requested_format);
        data.import_settings.prefer_bc7 = 1;
        data.import_settings.compress = 1;
    }
    if (const auto loaded{load_texture(data)}; !loaded)
    {
        return std::unexpected{loaded.error()};
    }
    if (settings.normal_map)
    {
        data.info.flags |= content::TextureFlags::is_imported_as_normal_map;
    }
    const DXGI_FORMAT format{static_cast<DXGI_FORMAT>(data.info.format)};
    if (!DirectX::IsCompressed(format) && requested_format != DXGI_FORMAT_UNKNOWN && format != requested_format &&
        !convert_texture_format(data, requested_format, settings.alpha_threshold))
    {
        return std::unexpected{AssetImportError::processing};
    }
    return pack_texture(data, path_utf8(settings.sources.front()));
}

auto import_ibl_map(const std::span<const std::filesystem::path> sources, const IblMap map, const bool mirror)
    -> std::expected<std::vector<u8>, AssetImportError>
{
    if (sources.empty())
    {
        log::error(log::Category::content, "An environment map has no source.");
        return std::unexpected{AssetImportError::missing_source};
    }
    TextureData data{};
    data.import_settings.sources.assign(sources.begin(), sources.end());
    data.import_settings.dimension = TextureDimension::texture_cube;
    data.import_settings.cubemap_size = map == IblMap::diffuse ? ibl::diffuse_cubemap_size : ibl::specular_cubemap_size;
    data.import_settings.mirror_cubemap = static_cast<u32>(mirror);
    data.import_settings.prefilter_cubemap = 1;
    if (const auto loaded{load_texture(data)}; !loaded)
    {
        return std::unexpected{loaded.error()};
    }
    if (map == IblMap::diffuse)
    {
        prefilter_diffuse_ibl(data);
    }
    else
    {
        prefilter_specular_ibl(data);
    }
    return pack_texture(data, path_utf8(sources.front()));
}

auto make_brdf_lut() -> std::expected<std::vector<u8>, AssetImportError>
{
    TextureData data{};
    compute_brdf_integration_lut(data);
    return pack_texture(data, "brdf-lut");
}

auto import_fbx(
    const std::filesystem::path &source,
    const GeometryImportSettings &settings,
    Progression *const progress) -> std::expected<Scene, AssetImportError>
{
    auto scene{load_scene(source, settings, progress)};
    if (scene)
    {
        process_scene(*scene, settings, progress);
    }
    return scene;
}

auto list_lod_groups(const std::filesystem::path &source, const GeometryImportSettings &settings)
    -> std::expected<std::vector<std::string>, AssetImportError>
{
    const auto scene{load_scene(source, settings, nullptr)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
    std::vector<std::string> names;
    names.reserve(scene->lod_groups.size());
    for (const LodGroup &group : scene->lod_groups)
    {
        names.push_back(group.name);
    }
    return names;
}

auto import_primitive(const PrimitiveInitInfo &info, const f32 smoothing_angle)
    -> std::expected<std::vector<u8>, AssetImportError>
{
    auto scene{create_primitive_mesh(info)};
    if (!scene)
    {
        log::error(
            log::Category::content, "Could not create primitive mesh (error {}).", std::to_underlying(scene.error()));
        return std::unexpected{AssetImportError::processing};
    }
    const GeometryImportSettings settings{
        .smoothing_angle = smoothing_angle,
        .calculate_normals = 1,
        .calculate_tangents = 1,
        .reverse_handedness = 0,
        .import_embedded_textures = 0,
        .import_animations = 0,
        .coalesce_meshes = 0,
    };
    process_scene(*scene, settings, nullptr);
    return pack_mesh(scene->lod_groups[0]);
}

auto pack_mesh(const LodGroup &group) -> std::expected<std::vector<u8>, AssetImportError>
{
    std::vector<u8> bytes{pack_geometry_for_engine(group)};
    if (bytes.empty())
    {
        log::error(log::Category::content, "Geometry packing produced no data for '{}'.", group.name);
        return std::unexpected{AssetImportError::processing};
    }
    return bytes;
}

}
