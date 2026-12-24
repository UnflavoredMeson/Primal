// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Graphics/Renderer.h"
#include "Graphics/UiDrawData.h"
#include "Platform/PlatformTypes.h"
#include "Platform/Window.h"

#include <imgui.h>

#include <filesystem>

// Dear ImGui on the engine: a window's events into ImGui, ImGui's textures as engine textures, and its draw data as
// the renderer's graphics::UiDrawData. One ImGui context, for one window.
namespace primal::editor::ui::imgui_backend
{

struct InitInfo
{
    platform::Window window;
    bool create_textures{true}; // false: no renderer (unit tests); ImGui's textures get no engine texture
};

// Creates the ImGui context, with docking on. Without a window (tests) nothing is saved to imgui.ini.
[[nodiscard]] auto initialize(const InitInfo &info) -> bool;
// Removes the engine textures it made and destroys the context.
auto shutdown() -> void;

// Call from the window's event callback.
auto on_window_event(const platform::WindowEvent &event) -> void;
// Starts an ImGui frame: display size and scale from the window, its cursor shape and text input.
auto new_frame(f32 delta_seconds) -> void;
// Ends the ImGui frame, creates or updates the textures it asked for, and converts its draw data. The result is valid
// until the next new_frame(); pass it to the renderer as SurfaceFrame::ui.
[[nodiscard]] auto render() -> const graphics::UiDrawData &;

// An offscreen surface's picture as an ImGui texture (graphics::create_offscreen_surface()). Render the surface before
// the window in render_frame() to show this frame's picture. An invalid surface draws nothing.
[[nodiscard]] auto surface_image(graphics::Surface surface) -> ImTextureID;

// A PNG file's picture, read at its first use and kept until shutdown(). Width 0: it can't be read.
struct FileImage
{
    ImTextureID id{ImTextureID_Invalid};
    u32 width{0};
    u32 height{0};
};
[[nodiscard]] auto file_image(const std::filesystem::path &png) -> FileImage;

// For tests: the display size in pixels and the scale, instead of the window's.
auto set_display_size_for_tests(f32 width, f32 height, f32 scale) -> void;
// For tests: replaces graphics::add_texture()/remove_texture() (used when InitInfo::create_textures is true).
using add_texture_function = id::id_type (*)(const u8 *data);
using remove_texture_function = void (*)(id::id_type id);
auto set_texture_functions_for_tests(add_texture_function add, remove_texture_function remove) -> void;

}
