// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "ViewLayout.h"

#include <filesystem>
#include <string>
#include <vector>

// What the editor remembers per user, besides ImGui's own layout file.
namespace primal::editor::model
{

struct EditorSettings
{
    std::vector<std::string> closed_panels; // titles
    f32 fly_speed{5.f};
    ViewLayout layout{};

    auto operator==(const EditorSettings &) const -> bool = default;
};

// The per-user folder with the editor's settings.
[[nodiscard]] auto editor_settings_folder() -> std::filesystem::path;

// The defaults for whatever is missing or of the wrong type. An unreadable file is kept as "<name>.bad".
[[nodiscard]] auto load_settings(const std::filesystem::path &file) -> EditorSettings;
// Logs a failure; the editor goes on without it.
auto save_settings(const std::filesystem::path &file, const EditorSettings &settings) -> void;

}
