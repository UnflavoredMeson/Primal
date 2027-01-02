// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorContent.h"

#include "Core/Log.h"

#include <algorithm>
#include <fstream>
#include <span>
#include <string_view>
#include <utility>

namespace primal::editor::model
{
namespace
{

struct ShaderPackFile
{
    std::vector<u64> words; // a shader pack must be aligned to 8 bytes
    size_t size{0};
};

auto read_file(const std::filesystem::path &file) -> ShaderPackFile
{
    std::ifstream stream{file, std::ios::binary | std::ios::ate};
    const std::streamoff size{stream ? std::streamoff{stream.tellg()} : 0};
    if (size <= 0)
    {
        return {};
    }
    ShaderPackFile result{.words = std::vector<u64>((static_cast<size_t>(size) + sizeof(u64) - 1) / sizeof(u64))};
    stream.seekg(0);
    if (stream.read(reinterpret_cast<char *>(result.words.data()), static_cast<std::streamsize>(size)))
    {
        result.size = static_cast<size_t>(size);
    }
    return result;
}

}

EditorContent::~EditorContent()
{
    unload();
}

auto EditorContent::load(const std::filesystem::path &shader_pack, const graphics::GraphicsPlatform platform)
    -> std::expected<void, EditorContentError>
{
    const ShaderPackFile file{read_file(shader_pack)};
    const std::span<const u8> bytes{reinterpret_cast<const u8 *>(file.words.data()), file.size};
    if (file.size == 0 || !content::add_shader_pack(bytes, platform, _shaders))
    {
        log::error(log::Category::editor, "The editor's shaders ({}) can't be read.", shader_pack.filename().string());
        return std::unexpected{EditorContentError::no_shaders};
    }
    const auto shader{[&](const std::string_view name)
                      {
                          const auto group{std::ranges::find(_shaders, name, &content::ShaderPackGroup::name)};
                          return group != _shaders.end() ? group->id : id::id_type{id::invalid_id};
                      }};
    graphics::MaterialInitInfo material{};
    material.type = graphics::MaterialType::opaque;
    material.surface = {.base_color = {150, 150, 150, 255}, .roughness = 200};
    material.shader_ids[graphics::ShaderType::vertex] = shader("EditorDefaultVS");
    material.shader_ids[graphics::ShaderType::pixel] = shader("EditorDefaultPS");
    _default_material = content::create_resource(&material, content::AssetType::material);
    if (!id::is_valid(_default_material))
    {
        log::error(log::Category::editor, "The editor's material can't be made.");
        return std::unexpected{EditorContentError::refused};
    }
    return {};
}

auto EditorContent::unload() -> void
{
    if (const id::id_type material{std::exchange(_default_material, id::invalid_id)}; id::is_valid(material))
    {
        content::destroy_resource(material, content::AssetType::material);
    }
    for (const content::ShaderPackGroup &group : std::exchange(_shaders, {}))
    {
        content::remove_shader_group(group.id);
    }
}

}
