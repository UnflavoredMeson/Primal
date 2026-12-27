// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "Content/ContentToEngine.h"
#include "Graphics/Renderer.h"
#include "SceneView.h"

#include <expected>
#include <filesystem>
#include <vector>

// The editor's own meshes and materials. They aren't part of any project and are never saved.
namespace primal::editor::model
{

enum class EditorContentError : u8
{
    no_shaders, // the shader pack is missing or can't be read
    refused,    // the renderer didn't take the material or the mesh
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

    // A gray cube, a meter wide.
    [[nodiscard]] auto placeholder() const -> const PlaceholderMesh &
    {
        return _placeholder;
    }

  private:
    std::vector<content::ShaderPackGroup> _shaders;
    PlaceholderMesh _placeholder{};
};

}
