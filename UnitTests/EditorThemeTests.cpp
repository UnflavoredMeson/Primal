// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PrimitiveTypes.h"
#include "ImGuiBackend.h"
#include "Platform/Platform.h"
#include "Theme.h"

#include <IconsLucide.h>
#include <doctest.h>
#include <imgui.h>
#include <misc/freetype/imgui_freetype.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <string_view>
#include <system_error>

using namespace primal;

// The editor's fonts and theme, without a window or a renderer.

namespace
{

namespace ui = editor::ui;
namespace backend = editor::ui::imgui_backend;

struct BackendSession
{
    BackendSession()
    {
        REQUIRE(backend::initialize({.window = {}, .create_textures = false}));
        backend::set_display_size_for_tests(800.f, 600.f, 1.f);
    }
    ~BackendSession()
    {
        backend::shutdown();
    }
    BackendSession(const BackendSession &) = delete;
    auto operator=(const BackendSession &) -> BackendSession & = delete;
    BackendSession(BackendSession &&) = delete;
    auto operator=(BackendSession &&) -> BackendSession & = delete;
};

auto fonts_folder() -> std::filesystem::path
{
    return platform::executable_directory() / "fonts";
}

auto byte_of(const f32 value) -> s32
{
    return static_cast<s32>(std::lround(value * 255.f));
}

}

TEST_SUITE_BEGIN("editor_ui");

TEST_CASE("theme: Inter and the icons load through FreeType")
{
    const BackendSession session{};
    REQUIRE(ui::load_fonts(fonts_folder()));
    const ui::Fonts fonts{ui::fonts()};
    REQUIRE(fonts.regular != nullptr);
    REQUIRE(fonts.heading != nullptr);
    CHECK(std::string_view{fonts.regular->GetDebugName()}.contains("Inter"));
    const ImFontAtlas &atlas{*ImGui::GetIO().Fonts};
    REQUIRE(atlas.FontLoaderName != nullptr);
    CHECK(std::string_view{atlas.FontLoaderName}.starts_with("FreeType"));
    REQUIRE(fonts.regular->Sources.Size == 2);
    CHECK((fonts.regular->Sources[0]->FontLoaderFlags & ImGuiFreeTypeLoaderFlags_LightHinting) != 0);

    backend::new_frame(1.f / 60.f);
    CHECK(ImGui::GetFont() == fonts.regular);
    for (ImFont *const font : {fonts.regular, fonts.heading})
    {
        ImGui::PushFont(font, 0.f);
        ImFontBaked *const baked{ImGui::GetFontBaked()};
        REQUIRE(baked != nullptr);
        const ImFontGlyph *const letter{baked->FindGlyphNoFallback(static_cast<ImWchar>('A'))};
        REQUIRE(letter != nullptr);
        CHECK(letter->SourceIdx == 0);
        // Play, and icons where Inter has private-use glyphs of its own: bug, circle-x, clapperboard, component, boxes.
        for (const ImWchar icon : {0xe13c, 0xe20c, 0xe084, 0xe29b, 0xe2ad, 0xe2d0})
        {
            const ImFontGlyph *const glyph{baked->FindGlyphNoFallback(icon)};
            REQUIRE(glyph != nullptr);
            CHECK(glyph->SourceIdx == 1); // the second source: Lucide, merged into Inter
        }
        ImGui::PopFont();
    }
    static_cast<void>(backend::render());
}

TEST_CASE("theme: fonts load from a folder whose name the system code page can't hold")
{
    const std::filesystem::path folder{
        std::filesystem::temp_directory_path() / std::filesystem::path{u8"primal-\u30d5\u30a9\u30f3\u30c8"}};
    std::error_code error;
    std::filesystem::remove_all(folder, error);
    std::filesystem::copy(fonts_folder(), folder, std::filesystem::copy_options::recursive, error);
    REQUIRE_FALSE(error);
    {
        const BackendSession session{};
        CHECK(ui::load_fonts(folder));
    }
    std::filesystem::remove_all(folder, error);
}

TEST_CASE("theme: a missing folder keeps ImGui's font")
{
    const BackendSession session{};
    CHECK_FALSE(ui::load_fonts("/nonexistent"));
    CHECK(ui::fonts().heading == nullptr);
    backend::new_frame(1.f / 60.f);
    ImGui::ShowDemoWindow();
    CHECK_FALSE(backend::render().lists.empty());
}

TEST_CASE("theme: the fonts are gone with their context")
{
    {
        const BackendSession session{};
        REQUIRE(ui::load_fonts(fonts_folder()));
        CHECK(ui::fonts().heading != nullptr);
    }
    CHECK(ui::fonts().heading == nullptr);
    const BackendSession session{};
    CHECK(ui::fonts().heading == nullptr);
}

TEST_CASE("theme: sizes scale, also when applied again")
{
    const BackendSession session{};
    ui::apply_theme(1.f);
    const f32 padding{ImGui::GetStyle().FramePadding.x};
    CHECK(padding > 0.f);
    ui::apply_theme(2.f);
    CHECK(ImGui::GetStyle().FramePadding.x == doctest::Approx(2.f * padding));
    ui::apply_theme(1.f);
    CHECK(ImGui::GetStyle().FramePadding.x == doctest::Approx(padding));
}

TEST_CASE("theme: a hairline shows around frames, and no default blue is left")
{
    const BackendSession session{};
    ui::apply_theme(1.f);
    const ImGuiStyle &style{ImGui::GetStyle()};
    CHECK(style.FrameBorderSize == doctest::Approx(1.f));
    CHECK(byte_of(style.Colors[ImGuiCol_Border].x) > byte_of(style.Colors[ImGuiCol_FrameBgHovered].x));
    // ImGui derives these from its own blue frames unless the theme sets them.
    for (const ImGuiCol index : {ImGuiCol_CheckboxSelectedBg, ImGuiCol_TreeLines})
    {
        const ImVec4 &color{style.Colors[index]};
        CHECK(byte_of(color.x) == byte_of(color.y));
        CHECK(byte_of(color.z) - byte_of(color.x) <= 8);
    }
}

TEST_CASE("theme: the axis colors differ from each other and from text")
{
    const std::array colors{
        ui::color(ui::Color::axis_x),
        ui::color(ui::Color::axis_y),
        ui::color(ui::Color::axis_z),
        ui::color(ui::Color::axis_w),
        ui::color(ui::Color::text)};
    for (size_t i{0}; i < colors.size(); ++i)
    {
        CHECK((colors[i] >> 24U) == 0xffU);
        for (size_t j{i + 1}; j < colors.size(); ++j)
        {
            CHECK(colors[i] != colors[j]);
        }
    }
    CHECK((ui::color(ui::Color::axis_x) & 0xffU) == 0xd9U); // red comes first
}

TEST_CASE("theme: the renderer's colors are the same ones, linear")
{
    const math::v4 linear{ui::linear_color(ui::Color::accent)};
    const u32 packed{ui::color(ui::Color::accent)};
    const auto encoded{
        [](const f32 value)
        {
            const f32 srgb{value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.f / 2.4f) - 0.055f};
            return static_cast<u32>(std::lround(srgb * 255.f));
        }};
    CHECK(encoded(linear.x) == (packed & 0xffu));
    CHECK(encoded(linear.y) == (packed >> 8u & 0xffu));
    CHECK(encoded(linear.z) == (packed >> 16u & 0xffu));
    CHECK(linear.w == 1.f);
}

TEST_SUITE_END();
