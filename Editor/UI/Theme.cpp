// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Theme.h"

#include "Core/Log.h"

#include <IconsLucide.h>
#include <imgui.h>
#include <misc/freetype/imgui_freetype.h>

#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace primal::editor::ui
{

namespace
{

constexpr f32 font_size{15.f};

constexpr std::string_view regular_file{"Inter-Regular.ttf"};
constexpr std::string_view heading_file{"Inter-SemiBold.ttf"};

// ImGui opens files from UTF-8 names. path::string() is the system code page on Windows, and throws for a character
// the code page can't hold.
auto utf8(const std::filesystem::path &path) -> std::string
{
    const std::u8string text{path.u8string()};
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}

// FreeType's light hinting snaps glyphs to the pixel grid vertically only: crisp baselines and stems at 15 px, with
// Inter's own letter spacing kept.
constexpr u32 font_loader_flags{ImGuiFreeTypeLoaderFlags_LightHinting};

// A font file with Lucide's icons merged into it.
auto add_font_with_icons(const std::filesystem::path &text_file, const std::filesystem::path &icon_file) -> ImFont *
{
    static constexpr ImWchar icon_ranges[]{ICON_MIN_LC, ICON_MAX_16_LC, 0};
    ImFontAtlas &atlas{*ImGui::GetIO().Fonts};
    // Inter has private-use glyphs of its own in the icons' range: those code points are Lucide's.
    ImFontConfig text_config{};
    text_config.GlyphExcludeRanges = icon_ranges;
    text_config.FontLoaderFlags = font_loader_flags;
    ImFont *const font{atlas.AddFontFromFileTTF(utf8(text_file).c_str(), font_size, &text_config)};
    if (!font)
    {
        return nullptr;
    }
    ImFontConfig config{};
    config.MergeMode = true;
    config.FontLoaderFlags = font_loader_flags;
    config.PixelSnapH = true;
    config.GlyphMinAdvanceX = font_size; // icons line up in lists
    config.GlyphOffset = {0.f, 2.f};     // Lucide's glyphs sit high next to Inter's
    return atlas.AddFontFromFileTTF(utf8(icon_file).c_str(), font_size, &config, icon_ranges) ? font : nullptr;
}

constexpr auto rgb(const u32 hex, const f32 alpha = 1.f) -> ImVec4
{
    return {
        static_cast<f32>((hex >> 16) & 0xff) / 255.f,
        static_cast<f32>((hex >> 8) & 0xff) / 255.f,
        static_cast<f32>(hex & 0xff) / 255.f,
        alpha};
}

// The palette.
constexpr u32 text{0xe4e4e7};
constexpr u32 text_disabled{0x71717a};
constexpr u32 window{0x1e1e22};
constexpr u32 child{0x141417};
constexpr u32 popup{0x18181b};
constexpr u32 border{0x2e2e33};
// ImGui has one border color for windows and frames: a step above frame_hovered, so a frame's hairline shows against
// its own fill and the window behind it.
constexpr u32 frame_border{0x333338};
constexpr u32 frame{0x27272a};
constexpr u32 frame_hovered{0x303036};
constexpr u32 frame_active{0x36363d};
constexpr u32 accent{0x4a7ba6};
constexpr u32 accent_hovered{0x5a8bb6};
constexpr u32 accent_active{0x3a6a93};
constexpr u32 warning{0xd9a441};
constexpr u32 error_text{0xe05f5f};
constexpr u32 primary_action{0x6bb86b};
constexpr u32 axis_x{0xd95252};
constexpr u32 axis_y{0x6bb852};
constexpr u32 axis_z{0x5280d9};
constexpr u32 axis_w{0x808080};
constexpr u32 grid{0xffffff};
constexpr f32 grid_alpha{0.11f};
constexpr f32 grid_major_alpha{0.25f};
constexpr f32 selection_alpha{0.45f};
constexpr f32 modal_dim_alpha{0.6f};

auto set_colors(ImGuiStyle &style) -> void
{
    const std::span<ImVec4, ImGuiCol_COUNT> colors{style.Colors};
    colors[ImGuiCol_Text] = rgb(text);
    colors[ImGuiCol_TextDisabled] = rgb(text_disabled);
    colors[ImGuiCol_WindowBg] = rgb(window);
    colors[ImGuiCol_ChildBg] = rgb(child);
    colors[ImGuiCol_PopupBg] = rgb(popup);
    colors[ImGuiCol_MenuBarBg] = rgb(popup);
    colors[ImGuiCol_Border] = rgb(frame_border);
    colors[ImGuiCol_BorderShadow] = {0.f, 0.f, 0.f, 0.f};
    colors[ImGuiCol_FrameBg] = rgb(frame);
    colors[ImGuiCol_FrameBgHovered] = rgb(frame_hovered);
    colors[ImGuiCol_FrameBgActive] = rgb(frame_active);
    colors[ImGuiCol_TitleBg] = rgb(popup);
    colors[ImGuiCol_TitleBgActive] = rgb(window);
    colors[ImGuiCol_TitleBgCollapsed] = rgb(popup);
    colors[ImGuiCol_ScrollbarBg] = rgb(child);
    colors[ImGuiCol_ScrollbarGrab] = rgb(frame_hovered);
    colors[ImGuiCol_ScrollbarGrabHovered] = rgb(frame_active);
    colors[ImGuiCol_ScrollbarGrabActive] = rgb(text_disabled);
    colors[ImGuiCol_CheckMark] = rgb(accent_hovered);
    // StyleColorsDark() derives these from its own blue frames before set_colors() runs: set them from the palette.
    colors[ImGuiCol_CheckboxSelectedBg] = rgb(frame_active);
    colors[ImGuiCol_TreeLines] = rgb(border);
    colors[ImGuiCol_TextLink] = rgb(accent_hovered);
    colors[ImGuiCol_InputTextCursor] = rgb(text);
    colors[ImGuiCol_SliderGrab] = rgb(accent);
    colors[ImGuiCol_SliderGrabActive] = rgb(accent_hovered);
    colors[ImGuiCol_Button] = rgb(frame);
    colors[ImGuiCol_ButtonHovered] = rgb(frame_hovered);
    colors[ImGuiCol_ButtonActive] = rgb(accent_active);
    colors[ImGuiCol_Header] = rgb(accent, selection_alpha);
    colors[ImGuiCol_HeaderHovered] = rgb(accent_hovered, selection_alpha);
    colors[ImGuiCol_HeaderActive] = rgb(accent_active, selection_alpha);
    colors[ImGuiCol_Separator] = rgb(border);
    colors[ImGuiCol_SeparatorHovered] = rgb(accent_hovered);
    colors[ImGuiCol_SeparatorActive] = rgb(accent);
    colors[ImGuiCol_ResizeGrip] = rgb(frame);
    colors[ImGuiCol_ResizeGripHovered] = rgb(accent_hovered);
    colors[ImGuiCol_ResizeGripActive] = rgb(accent);
    colors[ImGuiCol_Tab] = rgb(popup);
    colors[ImGuiCol_TabHovered] = rgb(frame_hovered);
    colors[ImGuiCol_TabSelected] = rgb(window);
    colors[ImGuiCol_TabSelectedOverline] = rgb(accent);
    colors[ImGuiCol_TabDimmed] = rgb(popup);
    colors[ImGuiCol_TabDimmedSelected] = rgb(window);
    colors[ImGuiCol_TabDimmedSelectedOverline] = rgb(border);
    colors[ImGuiCol_DockingPreview] = rgb(accent, 0.6f);
    colors[ImGuiCol_DockingEmptyBg] = rgb(child);
    colors[ImGuiCol_PlotLines] = rgb(text_disabled);
    colors[ImGuiCol_PlotLinesHovered] = rgb(accent_hovered);
    colors[ImGuiCol_PlotHistogram] = rgb(accent);
    colors[ImGuiCol_PlotHistogramHovered] = rgb(accent_hovered);
    colors[ImGuiCol_TableHeaderBg] = rgb(popup);
    colors[ImGuiCol_TableBorderStrong] = rgb(border);
    colors[ImGuiCol_TableBorderLight] = rgb(frame);
    colors[ImGuiCol_TextSelectedBg] = rgb(accent, selection_alpha);
    colors[ImGuiCol_DragDropTarget] = rgb(accent_hovered);
    colors[ImGuiCol_UnsavedMarker] = rgb(text);
    colors[ImGuiCol_NavCursor] = rgb(accent_hovered);
    colors[ImGuiCol_ModalWindowDimBg] = rgb(child, modal_dim_alpha);
}

}

auto load_fonts(const std::filesystem::path &fonts_folder) -> bool
{
    const std::filesystem::path regular{fonts_folder / regular_file};
    const std::filesystem::path heading{fonts_folder / heading_file};
    const std::filesystem::path icons{fonts_folder / "lucide.ttf"};
    std::error_code error{};
    for (const std::filesystem::path &file : {regular, heading, icons})
    {
        if (!std::filesystem::is_regular_file(file, error))
        {
            log::warning(log::Category::tools, "Editor font {} is missing: using ImGui's font.", utf8(file));
            return false;
        }
    }

    ImFont *const regular_font{add_font_with_icons(regular, icons)};
    if (!regular_font || !add_font_with_icons(heading, icons))
    {
        log::warning(log::Category::tools, "Editor fonts in {} couldn't be loaded.", utf8(fonts_folder));
        return false;
    }
    ImGui::GetIO().FontDefault = regular_font;
    return true;
}

auto fonts() -> Fonts
{
    // Looked up in the current context: the fonts go with the context they were loaded into, and a pointer kept here
    // could then be another font's address.
    Fonts found{};
    if (ImGui::GetCurrentContext() == nullptr)
    {
        return found;
    }
    for (ImFont *const font : ImGui::GetIO().Fonts->Fonts)
    {
        const std::string_view name{font->GetDebugName()}; // the file's name
        if (name == regular_file)
        {
            found.regular = font;
        }
        else if (name == heading_file)
        {
            found.heading = font;
        }
    }
    return found;
}

auto color(const Color c) -> u32
{
    const auto packed{[](const u32 hex, const f32 alpha = 1.f)
                      { return ImGui::ColorConvertFloat4ToU32(rgb(hex, alpha)); }};
    switch (c)
    {
        case Color::text: return packed(text);
        case Color::disabled: return packed(text_disabled);
        case Color::accent: return packed(accent_hovered);
        case Color::warning: return packed(warning);
        case Color::error: return packed(error_text);
        case Color::primary_action: return packed(primary_action);
        case Color::axis_x: return packed(axis_x);
        case Color::axis_y: return packed(axis_y);
        case Color::axis_z: return packed(axis_z);
        case Color::axis_w: return packed(axis_w);
        case Color::grid: return packed(grid, grid_alpha);
        case Color::grid_major: return packed(grid, grid_major_alpha);
    }
    return packed(text);
}

auto linear_color(const Color c) -> math::v4
{
    const ImVec4 srgb{ImGui::ColorConvertU32ToFloat4(color(c))};
    const auto linear{[](const f32 value)
                      { return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f); }};
    return {.x = linear(srgb.x), .y = linear(srgb.y), .z = linear(srgb.z), .w = srgb.w};
}

auto apply_theme(const f32 scale) -> void
{
    ImGuiStyle &current{ImGui::GetStyle()};
    ImGuiStyle style{};
    ImGui::StyleColorsDark(&style);
    // The font scale factors belong to the backend (display scale).
    style.FontSizeBase = current.FontSizeBase;
    style.FontScaleMain = current.FontScaleMain;
    style.FontScaleDpi = current.FontScaleDpi;

    style.WindowPadding = {10.f, 10.f};
    style.FramePadding = {8.f, 5.f};
    style.ItemSpacing = {8.f, 6.f};
    style.ItemInnerSpacing = {6.f, 6.f};
    style.IndentSpacing = 18.f;
    style.ScrollbarSize = 12.f;
    style.GrabMinSize = 10.f;
    style.WindowRounding = 4.f; // floating windows only: ImGui draws docked panes square
    style.ChildRounding = 4.f;
    style.FrameRounding = 4.f;
    style.PopupRounding = 4.f;
    style.GrabRounding = 4.f;
    style.TabRounding = 4.f;
    style.ScrollbarRounding = 6.f;
    style.WindowBorderSize = 1.f;
    style.FrameBorderSize = 1.f; // hairlines around fields and buttons
    style.PopupBorderSize = 1.f;
    style.WindowMenuButtonPosition = ImGuiDir_None;
    set_colors(style);
    style.ScaleAllSizes(scale);
    current = style;
}

}
