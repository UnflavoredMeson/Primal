// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

#include <filesystem>

struct ImFont;

// The editor's look: Inter with Lucide's icons merged in, more padding and spacing, light rounding, neutral dark grays
// with a desaturated blue accent. Every color of the editor is in Theme.cpp. Call after imgui_backend::initialize().
namespace primal::editor::ui
{

// The colors that aren't in ImGui's style, or that code outside the UI layer needs.
enum class Color : u8
{
    text,
    disabled,
    accent,
    warning,
    error,
    primary_action, // the one action a bar leads with (Run)
    axis_x,
    axis_y,
    axis_z,
    axis_w,
    grid, // the viewport's ground lines, see-through
    grid_major,
};
// Packed as ImGui packs colors (0xAABBGGRR).
[[nodiscard]] auto color(Color c) -> u32;
// The same for the renderer, whose colors are linear.
[[nodiscard]] auto linear_color(Color c) -> math::v4;

struct Fonts
{
    ImFont *regular{nullptr}; // the default font
    ImFont *heading{nullptr};
};

// Inter-Regular 15 px with Lucide's icons (ICON_LC_* in IconsLucide.h) as the default font, and Inter-SemiBold 15 px
// (also with the icons) as fonts().heading, from `fonts_folder`. False (a warning logged): a file is missing, and ImGui
// keeps its own font.
[[nodiscard]] auto load_fonts(const std::filesystem::path &fonts_folder) -> bool;
// The loaded fonts; null pointers when none were loaded into the current ImGui context.
[[nodiscard]] auto fonts() -> Fonts;
// The theme's sizes times `scale` (the display scale) and its colors. Call again when the scale changes.
auto apply_theme(f32 scale) -> void;

}
