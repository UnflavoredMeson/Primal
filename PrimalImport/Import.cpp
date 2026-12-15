// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Import.h"

#include "Common/PlatformDetection.h"
#include "Content/ContentToEngine.h"
#include "ContentTools.h"
#include "Core/Log.h"
#include "EnginePacking.h"
#include "EnvMapProcessing.h"
#include "FbxImporter.h"
#include "ImageLoading.h"
#include "PrimitiveMesh.h"
#include "TextureImporter.h"

#include <DirectXTex.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if PRIMAL_PLATFORM_WINDOWS
#include <Windows.h>
#endif

namespace primal::import
{
namespace
{

[[nodiscard]] auto path_utf8(const std::filesystem::path &path) -> std::string
{
    const std::u8string text{path.u8string()};
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}

[[nodiscard]] auto geometry_settings(const Options &options) -> tools::GeometryImportSettings
{
    return {
        .smoothing_angle = options.smoothing_angle,
        .calculate_normals = static_cast<u8>(options.calculate_normals),
        .calculate_tangents = static_cast<u8>(options.calculate_tangents),
        .reverse_handedness = static_cast<u8>(options.reverse_handedness),
        .import_embedded_textures = 0,
        .import_animations = 0,
        .coalesce_meshes = static_cast<u8>(options.coalesce),
    };
}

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

[[nodiscard]] auto convert_texture_format(tools::TextureData &data, const DXGI_FORMAT format, const f32 alpha_threshold)
    -> bool
{
    const tools::TextureInfo &info{data.info};
    DirectX::TexMetadata metadata{};
    metadata.width = info.width;
    metadata.height = info.height;
    metadata.depth = 1;
    metadata.arraySize = info.array_size;
    metadata.mipLevels = info.mip_levels;
    metadata.format = static_cast<DXGI_FORMAT>(info.format);
    metadata.dimension = DirectX::TEX_DIMENSION_TEXTURE2D;
    metadata.miscFlags =
        (info.flags & content::TextureFlags::is_cube_map) != 0 ? std::to_underlying(DirectX::TEX_MISC_TEXTURECUBE) : 0u;

    DirectX::ScratchImage source;
    if (FAILED(source.Initialize(metadata)) || source.GetImageCount() != info.array_size * info.mip_levels)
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
    return tools::is_srgb_file(bytes);
}

[[nodiscard]] auto selected_output_format(const Options &options, const std::filesystem::path &input) -> DXGI_FORMAT
{
    DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};
    switch (options.format)
    {
        case TextureFormat::automatic:
            if (options.normal_map)
            {
                format = DXGI_FORMAT_BC5_UNORM;
            }
            else if (options.color_space == ColorSpace::linear)
            {
                format = DXGI_FORMAT_BC7_UNORM;
            }
            else if (options.color_space == ColorSpace::srgb)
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

    if (options.color_space == ColorSpace::srgb && format != DXGI_FORMAT_UNKNOWN)
    {
        return DirectX::MakeSRGB(format);
    }
    if (options.color_space == ColorSpace::linear && DirectX::IsSRGB(format))
    {
        return DirectX::MakeTypelessUNORM(DirectX::MakeTypeless(format));
    }
    if (options.color_space == ColorSpace::automatic && options.format != TextureFormat::automatic &&
        (options.format == TextureFormat::bc1 || options.format == TextureFormat::bc3 ||
         options.format == TextureFormat::bc7 || options.format == TextureFormat::rgba8) &&
        is_srgb_source(input))
    {
        return DirectX::MakeSRGB(format);
    }
    return format;
}

[[nodiscard]] auto import_texture_blob(const Command &command) -> std::expected<std::vector<u8>, ImportError>
{
    tools::TextureData data{};
    data.import_settings.sources.emplace_back(command.input);
    data.import_settings.dimension = tools::TextureDimension::texture_2d;
    data.import_settings.mip_levels = command.options.mip_levels;
    data.import_settings.alpha_threshold = command.options.alpha_threshold;

    if (command.kind == InputKind::ibl_diffuse || command.kind == InputKind::ibl_specular)
    {
        data.import_settings.dimension = tools::TextureDimension::texture_cube;
        data.import_settings.cubemap_size = command.kind == InputKind::ibl_diffuse ? tools::ibl::diffuse_cubemap_size
                                                                                   : tools::ibl::specular_cubemap_size;
        data.import_settings.mirror_cubemap = static_cast<u32>(command.options.mirror);
        data.import_settings.prefilter_cubemap = 1;
        data.import_settings.mip_levels = 1;
    }
    else
    {
        const DXGI_FORMAT requested_format{selected_output_format(command.options, command.input)};
        if (requested_format == DXGI_FORMAT_UNKNOWN || DirectX::IsCompressed(requested_format))
        {
            data.import_settings.output_format = std::to_underlying(requested_format);
            data.import_settings.prefer_bc7 = 1;
            data.import_settings.compress = 1;
        }
        else
        {
            data.import_settings.compress = 0;
        }
    }

    if (command.kind != InputKind::brdf_lut)
    {
        tools::import_texture(data);
        if (data.info.import_error != tools::ImportError::succeeded)
        {
            log::error(
                log::Category::content,
                "Could not import texture '{}': error {}.",
                path_utf8(command.input),
                data.info.import_error);
            return std::unexpected{ImportError::input};
        }
        if (command.kind == InputKind::image)
        {
            if (command.options.normal_map)
            {
                data.info.flags |= content::TextureFlags::is_imported_as_normal_map;
            }
        }
    }

    if (command.kind == InputKind::ibl_diffuse)
    {
        tools::prefilter_diffuse_ibl(data);
    }
    else if (command.kind == InputKind::ibl_specular)
    {
        tools::prefilter_specular_ibl(data);
    }
    else if (command.kind == InputKind::brdf_lut)
    {
        tools::compute_brdf_integration_lut(data);
    }
    if (data.info.import_error != tools::ImportError::succeeded)
    {
        log::error(log::Category::content, "Texture processing failed for '{}'.", path_utf8(command.input));
        return std::unexpected{ImportError::processing};
    }

    if (command.kind == InputKind::image && !DirectX::IsCompressed(static_cast<DXGI_FORMAT>(data.info.format)))
    {
        const DXGI_FORMAT requested_format{selected_output_format(command.options, command.input)};
        if (requested_format != DXGI_FORMAT_UNKNOWN && static_cast<DXGI_FORMAT>(data.info.format) != requested_format &&
            !convert_texture_format(data, requested_format, command.options.alpha_threshold))
        {
            return std::unexpected{ImportError::processing};
        }
    }

    std::vector<u8> blob{tools::pack_texture_for_engine(data)};
    if (blob.empty())
    {
        log::error(log::Category::content, "Texture packing produced no data for '{}'.", path_utf8(command.input));
        return std::unexpected{ImportError::processing};
    }
    return blob;
}

[[nodiscard]] auto import_geometry_blob(const Command &command) -> std::expected<std::vector<u8>, ImportError>
{
    if (command.kind == InputKind::primitive)
    {
        tools::PrimitiveInitInfo info{.type = command.primitive};
        for (size_t index{}; index < command.options.segments.size(); ++index)
        {
            info.segments[index] = command.options.segments[index];
        }
        info.size = {
            .x = command.options.size[0],
            .y = command.options.size[1],
            .z = command.options.size[2],
        };
        auto scene{tools::create_primitive_mesh(info)};
        if (!scene)
        {
            log::error(
                log::Category::content,
                "Could not create primitive mesh (error {}).",
                std::to_underlying(scene.error()));
            return std::unexpected{ImportError::processing};
        }
        const tools::GeometryImportSettings settings{
            .smoothing_angle = command.options.smoothing_angle,
            .calculate_normals = 1,
            .calculate_tangents = 1,
            .reverse_handedness = 0,
            .import_embedded_textures = 0,
            .import_animations = 0,
            .coalesce_meshes = 0,
        };
        tools::process_scene(*scene, settings, nullptr);
        std::vector<u8> blob{tools::pack_geometry_for_engine(scene->lod_groups[0])};
        if (blob.empty())
        {
            log::error(log::Category::content, "Primitive geometry packing produced no data.");
            return std::unexpected{ImportError::processing};
        }
        return blob;
    }

    const tools::GeometryImportSettings settings{geometry_settings(command.options)};
    auto scene{tools::load_fbx(command.input, settings, nullptr)};
    if (!scene)
    {
        log::error(
            log::Category::content,
            "Could not load FBX '{}': error {}.",
            path_utf8(command.input),
            std::to_underlying(scene.error()));
        return std::unexpected{ImportError::input};
    }
    tools::process_scene(*scene, settings, nullptr);
    const auto selected{std::ranges::find_if(
        scene->lod_groups,
        [&command](const tools::LodGroup &group)
        { return command.options.lod_group.empty() || group.name == command.options.lod_group; })};
    if (selected == scene->lod_groups.end())
    {
        log::error(log::Category::content, "Unknown LOD group '{}'. Available groups:", command.options.lod_group);
        for (const tools::LodGroup &group : scene->lod_groups)
        {
            log::error(log::Category::content, "  {}", group.name);
        }
        return std::unexpected{ImportError::input};
    }
    std::vector<u8> blob{tools::pack_geometry_for_engine(*selected)};
    if (blob.empty())
    {
        log::error(log::Category::content, "FBX geometry packing produced no data for '{}'.", path_utf8(command.input));
        return std::unexpected{ImportError::processing};
    }
    return blob;
}

[[nodiscard]] auto list_fbx_groups(const Command &command) -> std::expected<void, ImportError>
{
    const tools::GeometryImportSettings settings{geometry_settings(command.options)};
    auto scene{tools::load_fbx(command.input, settings, nullptr)};
    if (!scene)
    {
        log::error(
            log::Category::content,
            "Could not load FBX '{}': error {}.",
            path_utf8(command.input),
            std::to_underlying(scene.error()));
        return std::unexpected{ImportError::input};
    }
    tools::process_scene(*scene, settings, nullptr);
    // --list is command output consumed by scripts, not a log message.
    for (const tools::LodGroupSummary &group : tools::summarize(*scene))
    {
        std::cout << group.name << "  meshes " << group.mesh_count << "  vertices " << group.vertex_count
                  << "  indices " << group.index_count << '\n';
    }
    return {};
}

[[nodiscard]] auto write_output(const std::filesystem::path &output, const std::span<const u8> bytes)
    -> std::expected<void, ImportError>
{
    std::error_code error{};
    const std::filesystem::path parent{output.parent_path()};
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, error);
    }
    if (error)
    {
        log::error(
            log::Category::tools, "Could not create output folder '{}': {}.", path_utf8(parent), error.message());
        return std::unexpected{ImportError::output};
    }

    std::filesystem::path temporary{output};
    temporary += ".tmp";
    std::ofstream file{temporary, std::ios::binary | std::ios::trunc};
    if (!file)
    {
        std::filesystem::remove(temporary, error);
        log::error(log::Category::tools, "Could not open temporary output '{}'.", path_utf8(temporary));
        return std::unexpected{ImportError::output};
    }
    file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file)
    {
        std::filesystem::remove(temporary, error);
        log::error(log::Category::tools, "Could not write temporary output '{}'.", path_utf8(temporary));
        return std::unexpected{ImportError::output};
    }

#if PRIMAL_PLATFORM_WINDOWS
    if (!MoveFileExW(temporary.c_str(), output.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        const DWORD error_code{GetLastError()};
        std::filesystem::remove(temporary, error);
        log::error(log::Category::tools, "Could not rename output file (Windows error {}).", error_code);
        return std::unexpected{ImportError::output};
    }
#else
    std::filesystem::rename(temporary, output, error);
    if (error)
    {
        const std::string reason{error.message()};
        std::filesystem::remove(temporary, error);
        log::error(log::Category::tools, "Could not publish output '{}': {}.", path_utf8(output), reason);
        return std::unexpected{ImportError::output};
    }
#endif
    return {};
}

}

auto run_import(const Command &command) -> std::expected<void, ImportError>
{
    if (command.kind == InputKind::list)
    {
        return list_fbx_groups(command);
    }
    if (command.output.empty())
    {
        log::error(log::Category::tools, "The output path is empty.");
        return std::unexpected{ImportError::output};
    }
    if (command.kind == InputKind::fbx && command.options.reverse_handedness)
    {
        log::warning(log::Category::tools, "Reverse handedness is not implemented and is ignored.");
    }

    std::expected<std::vector<u8>, ImportError> blob{
        command.kind == InputKind::fbx || command.kind == InputKind::primitive ? import_geometry_blob(command)
                                                                               : import_texture_blob(command)};
    if (!blob)
    {
        return std::unexpected{blob.error()};
    }
    return write_output(command.output, *blob);
}

}
