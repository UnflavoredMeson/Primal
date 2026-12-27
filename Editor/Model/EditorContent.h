// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "Content/ContentToEngine.h"
#include "Graphics/Renderer.h"

#include <expected>
#include <filesystem>
#include <vector>

// The editor's own materials. They aren't part of any project and are never saved.
namespace primal::editor::model
{

enum class EditorContentError : u8
{
    no_shaders, // the shader pack is missing or can't be read
    refused,    // the renderer didn't take the material
};

class EditorContent
{
  public:
    EditorContent() = default;
    ~EditorContent();
    EditorContent(const EditorContent &) = delete;
    auto operator=(const EditorContent &) -> EditorContent & = delete;
    EditorContent(EditorContent &&) = delete;
    auto operator=(EditorContent &&) -> EditorContent & = delete;

    // While the renderer runs. What was made before an error is kept until unload().
    [[nodiscard]] auto load(const std::filesystem::path &shader_pack, graphics::GraphicsPlatform platform)
        -> std::expected<void, EditorContentError>;
    // Before the renderer stops, and after a graphics::scene::prepare() without the entities that use it.
    auto unload() -> void;

    // Gray, for every mesh until materials are assets.
    [[nodiscard]] auto default_material() const -> id::id_type
    {
        return _default_material;
    }

  private:
    std::vector<content::ShaderPackGroup> _shaders;
    id::id_type _default_material{id::invalid_id};
};

}
