// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Import.h"

#include "AssetImport.h"
#include "Common/PlatformDetection.h"
#include "Core/Log.h"
#include "FbxImporter.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <system_error>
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

[[nodiscard]] auto to_import_error(const tools::AssetImportError error) -> ImportError
{
    const bool is_processing{
        error == tools::AssetImportError::processing || error == tools::AssetImportError::no_gpu ||
        error == tools::AssetImportError::too_large};
    return is_processing ? ImportError::processing : ImportError::input;
}

[[nodiscard]] auto import_lod_group(const Command &command) -> std::expected<std::vector<u8>, tools::AssetImportError>
{
    const auto scene{tools::import_fbx(command.input, geometry_settings(command.options), nullptr)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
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
        return std::unexpected{tools::AssetImportError::bad_source};
    }
    return tools::pack_mesh(*selected);
}

[[nodiscard]] auto primitive_info(const Command &command) -> tools::PrimitiveInitInfo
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
    return info;
}

[[nodiscard]] auto import_asset(const Command &command) -> std::expected<std::vector<u8>, tools::AssetImportError>
{
    const Options &options{command.options};
    switch (command.kind)
    {
        case InputKind::fbx: return import_lod_group(command);
        case InputKind::primitive: return tools::import_primitive(primitive_info(command), options.smoothing_angle);
        case InputKind::image:
            return tools::import_image(
                {.sources = {command.input},
                 .format = options.format,
                 .color_space = options.color_space,
                 .normal_map = options.normal_map,
                 .mip_levels = options.mip_levels,
                 .alpha_threshold = options.alpha_threshold});
        case InputKind::ibl_diffuse:
            return tools::import_ibl_map({&command.input, 1}, tools::IblMap::diffuse, options.mirror);
        case InputKind::ibl_specular:
            return tools::import_ibl_map({&command.input, 1}, tools::IblMap::specular, options.mirror);
        case InputKind::brdf_lut: return tools::make_brdf_lut();
        case InputKind::list: break;
    }
    return std::unexpected{tools::AssetImportError::bad_source};
}

[[nodiscard]] auto list_fbx_groups(const Command &command) -> std::expected<void, ImportError>
{
    const auto scene{tools::import_fbx(command.input, geometry_settings(command.options), nullptr)};
    if (!scene)
    {
        return std::unexpected{to_import_error(scene.error())};
    }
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
    const auto blob{import_asset(command)};
    if (!blob)
    {
        return std::unexpected{to_import_error(blob.error())};
    }
    return write_output(command.output, *blob);
}

}
