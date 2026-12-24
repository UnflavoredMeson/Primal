// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Content/ContentToEngine.h"
#include "Graphics/Renderer.h"
#include "Graphics/UiDrawData.h"
#include "ImGuiBackend.h"
#include "TestContent.h"
#include "TestSession.h"

#include <doctest.h>
#include <imgui.h>

#include <vector>

using namespace primal;

// The renderer's UI pass: graphics::UiDrawData drawn over a surface after post-processing. Validation (Vulkan's
// layer, D3D12's debug layer) must stay clean; the picture is the user's to check.

namespace
{

constexpr u32 frame_count{3};
constexpr u32 white{0xffff'ffff};

auto create_white_texture() -> id::id_type
{
    const std::vector<u8> blob{graphics_test::make_checkerboard_texture(4, false, white, white)};
    const id::id_type id{content::create_resource(blob.data(), content::AssetType::texture)};
    REQUIRE(id::is_valid(id));
    return id;
}

// A quad from (x, y) to (x + w, y + h) in pixels, as 4 vertices and 6 indices appended to the lists.
auto add_quad(
    std::vector<graphics::UiVertex> &vertices,
    std::vector<graphics::ui_index> &indices,
    const f32 x,
    const f32 y,
    const f32 w,
    const f32 h,
    const u32 color) -> void
{
    const auto base{static_cast<graphics::ui_index>(vertices.size() & 0xffff)};
    vertices.push_back({.position = {.x = x, .y = y}, .uv = {.x = 0.f, .y = 0.f}, .color = color});
    vertices.push_back({.position = {.x = x + w, .y = y}, .uv = {.x = 1.f, .y = 0.f}, .color = color});
    vertices.push_back({.position = {.x = x + w, .y = y + h}, .uv = {.x = 1.f, .y = 1.f}, .color = color});
    vertices.push_back({.position = {.x = x, .y = y + h}, .uv = {.x = 0.f, .y = 1.f}, .color = color});
    for (const u32 i : {0u, 1u, 2u, 0u, 2u, 3u})
    {
        indices.push_back(static_cast<graphics::ui_index>(base + i));
    }
}

// One surface frame with `ui` over it, `count` times.
auto render_frames(const graphics_test::View &view, const graphics::UiDrawData *const ui, const u32 count) -> void
{
    for (u32 i{0}; i < count; ++i)
    {
        graphics_test::pump_events();
        const graphics::SurfaceFrame frame{.surface = view.surface, .ui = ui};
        graphics::render_frame({&frame, 1});
    }
}

}

TEST_SUITE_BEGIN("ui pass");

TEST_CASE("one quad")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: one quad", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};

    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> indices;
    add_quad(vertices, indices, 20.f, 20.f, 200.f, 100.f, 0xff20'80ff);
    const graphics::UiDrawCommand command{
        .clip_rect = {.x = 0.f, .y = 0.f, .z = 320.f, .w = 240.f}, .texture_id = texture, .index_count = 6};
    const graphics::UiDrawList list{.vertices = vertices, .indices = indices, .commands = {&command, 1}};
    const graphics::UiDrawData ui{.lists = {&list, 1}};

    render_frames(view, &ui, frame_count);

    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("two clipped quads")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: two clipped quads", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};

    // Two quads in one list; both commands draw the whole list, and the clip rectangles are what keep each quad in
    // its own half of the surface.
    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> indices;
    add_quad(vertices, indices, 10.f, 10.f, 140.f, 220.f, 0xff00'80ff);
    add_quad(vertices, indices, 170.f, 10.f, 140.f, 220.f, 0xffff'8040);
    const graphics::UiDrawCommand commands[]{
        {.clip_rect = {.x = 0.f, .y = 0.f, .z = 160.f, .w = 240.f}, .texture_id = texture, .index_count = 12},
        {.clip_rect = {.x = 160.f, .y = 0.f, .z = 320.f, .w = 240.f}, .texture_id = texture, .index_count = 12},
    };
    const graphics::UiDrawList list{.vertices = vertices, .indices = indices, .commands = commands};
    const graphics::UiDrawData ui{.lists = {&list, 1}};

    render_frames(view, &ui, frame_count);

    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("clip rects outside the surface")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: clip rects", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};

    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> indices;
    add_quad(vertices, indices, -50.f, -50.f, 500.f, 400.f, 0x80ff'ffff);
    const graphics::UiDrawCommand commands[]{
        {.clip_rect = {.x = -100.f, .y = -100.f, .z = 5000.f, .w = 5000.f},
         .texture_id = texture,
         .index_count = 6}, // larger than it
        {.clip_rect = {.x = 200.f, .y = 100.f, .z = 900.f, .w = 900.f},
         .texture_id = texture,
         .index_count = 6}, // partly outside
        {.clip_rect = {.x = 1000.f, .y = 1000.f, .z = 1200.f, .w = 1200.f},
         .texture_id = texture,
         .index_count = 6}, // fully outside
        {.clip_rect = {.x = 50.f, .y = 50.f, .z = 50.f, .w = 50.f}, .texture_id = texture, .index_count = 6}, // empty
        {.clip_rect = {.x = 100.f, .y = 100.f, .z = 40.f, .w = 40.f},
         .texture_id = texture,
         .index_count = 6}, // inverted
        {.clip_rect = {.x = -300.f, .y = -300.f, .z = -200.f, .w = -200.f},
         .texture_id = texture,
         .index_count = 6}, // left and above
    };
    const graphics::UiDrawList list{.vertices = vertices, .indices = indices, .commands = commands};
    const graphics::UiDrawData ui{.lists = {&list, 1}};

    render_frames(view, &ui, frame_count);

    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("vertex offset over 65535")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: vertex offset", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};

    // 17,500 quads = 70,000 vertices. 16-bit indices reach the second half through the command's vertex offset.
    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> first_indices;
    std::vector<graphics::ui_index> second_indices;
    constexpr u32 quad_count{17'500};
    constexpr u32 first_half_quads{16'384}; // 65,536 vertices
    for (u32 q{0}; q < quad_count; ++q)
    {
        const f32 x{static_cast<f32>(q % 64) * 5.f};
        const f32 y{static_cast<f32>((q / 64) % 48) * 5.f};
        // The second part's indices start from 0 again, relative to its command's vertex offset.
        std::vector<graphics::ui_index> &indices{q < first_half_quads ? first_indices : second_indices};
        std::vector<graphics::UiVertex> scratch;
        add_quad(scratch, indices, x, y, 4.f, 4.f, 0xff00'ff00);
        const u32 local_base{q < first_half_quads ? q * 4 : (q - first_half_quads) * 4};
        for (u32 i{static_cast<u32>(indices.size()) - 6}; i < indices.size(); ++i)
        {
            indices[i] = static_cast<graphics::ui_index>(indices[i] + local_base);
        }
        vertices.insert(vertices.end(), scratch.begin(), scratch.end());
    }
    REQUIRE(vertices.size() == 70'000);

    std::vector<graphics::ui_index> indices{first_indices};
    indices.insert(indices.end(), second_indices.begin(), second_indices.end());
    const graphics::UiDrawCommand commands[]{
        {.clip_rect = {.x = 0.f, .y = 0.f, .z = 320.f, .w = 240.f},
         .texture_id = texture,
         .index_offset = 0,
         .index_count = static_cast<u32>(first_indices.size()),
         .vertex_offset = 0},
        {.clip_rect = {.x = 0.f, .y = 0.f, .z = 320.f, .w = 240.f},
         .texture_id = texture,
         .index_offset = static_cast<u32>(first_indices.size()),
         .index_count = static_cast<u32>(second_indices.size()),
         .vertex_offset = first_half_quads * 4},
    };
    const graphics::UiDrawList list{.vertices = vertices, .indices = indices, .commands = commands};
    const graphics::UiDrawData ui{.lists = {&list, 1}};

    render_frames(view, &ui, frame_count);

    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("empty and absent")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: empty", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }

    render_frames(view, nullptr, frame_count);

    const graphics::UiDrawData no_lists{};
    render_frames(view, &no_lists, frame_count);

    const graphics::UiDrawList empty_list{};
    const graphics::UiDrawData one_empty_list{.lists = {&empty_list, 1}};
    render_frames(view, &one_empty_list, frame_count);

    session.shutdown_and_check();
}

TEST_CASE("two surfaces and a resize")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    graphics_test::View &first{session.add_view("UI pass: first", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    graphics_test::View &second{session.add_view("UI pass: second", 240, 320, true)};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};

    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> indices;
    add_quad(vertices, indices, 10.f, 10.f, 300.f, 300.f, 0xc0ff'8040);
    const graphics::UiDrawCommand command{
        .clip_rect = {.x = 0.f, .y = 0.f, .z = 4096.f, .w = 4096.f}, .texture_id = texture, .index_count = 6};
    const graphics::UiDrawList list{.vertices = vertices, .indices = indices, .commands = {&command, 1}};
    const graphics::UiDrawData ui{.lists = {&list, 1}};

    const auto render_both = [&](const u32 count)
    {
        for (u32 i{0}; i < count; ++i)
        {
            graphics_test::pump_events();
            const graphics::SurfaceFrame frames[]{
                {.surface = first.surface, .ui = &ui},
                {.surface = second.surface,
                 .info = {.camera_entity = id::id_type{second.camera_entity.get_id()}},
                 .ui = &ui},
            };
            graphics::render_frame(frames);
        }
    };

    render_both(frame_count);
    first.window.resize(640, 400);
    render_both(frame_count);
    first.window.resize(64, 48);
    render_both(frame_count);

    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("shader reload")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: reload", 320, 240, false)};
    if (!session.is_running())
    {
        return;
    }
    const id::id_type texture{create_white_texture()};

    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> indices;
    add_quad(vertices, indices, 20.f, 20.f, 100.f, 100.f, 0xffff'ffff);
    const graphics::UiDrawCommand command{
        .clip_rect = {.x = 0.f, .y = 0.f, .z = 320.f, .w = 240.f}, .texture_id = texture, .index_count = 6};
    const graphics::UiDrawList list{.vertices = vertices, .indices = indices, .commands = {&command, 1}};
    const graphics::UiDrawData ui{.lists = {&list, 1}};

    render_frames(view, &ui, frame_count);
    CHECK(graphics::reload_shaders() == graphics::ShaderReloadResult::succeeded);
    render_frames(view, &ui, frame_count);

    content::destroy_resource(texture, content::AssetType::texture);
    session.shutdown_and_check();
}

TEST_CASE("imgui demo")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: ImGui demo", 960, 640, false)};
    if (!session.is_running())
    {
        return;
    }
    REQUIRE(editor::ui::imgui_backend::initialize({.window = view.window}));
    ImGui::GetIO().IniFilename = nullptr; // the same windows on every run

    for (u32 i{0}; i < 10; ++i)
    {
        graphics_test::pump_events();
        editor::ui::imgui_backend::new_frame(1.f / 60.f);
        ImGui::DockSpaceOverViewport(0, nullptr, ImGuiDockNodeFlags_PassthruCentralNode);
        ImGui::ShowDemoWindow();
        const graphics::UiDrawData &ui{editor::ui::imgui_backend::render()};
        const graphics::SurfaceFrame frame{.surface = view.surface, .ui = &ui};
        graphics::render_frame({&frame, 1});
    }

    editor::ui::imgui_backend::shutdown();
    session.shutdown_and_check();
}

TEST_CASE("imgui texture recreation")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("UI pass: ImGui textures", 640, 480, false)};
    if (!session.is_running())
    {
        return;
    }
    REQUIRE(editor::ui::imgui_backend::initialize({.window = view.window}));
    ImGui::GetIO().IniFilename = nullptr; // the same windows on every run

    // A new font size each frame makes ImGui bake glyphs and ask for an updated atlas while earlier frames are still
    // in flight. Each update is a new engine texture, so the atlas's id changes.
    std::vector<ImTextureID> atlas_ids;
    for (u32 i{0}; i < 5; ++i)
    {
        graphics_test::pump_events();
        ImGui::GetStyle().FontScaleMain = 1.f + 0.5f * static_cast<f32>(i);
        editor::ui::imgui_backend::new_frame(1.f / 60.f);
        ImGui::ShowDemoWindow();
        const graphics::UiDrawData &ui{editor::ui::imgui_backend::render()};
        REQUIRE_FALSE(ImGui::GetPlatformIO().Textures.empty());
        atlas_ids.push_back(ImGui::GetPlatformIO().Textures[0]->GetTexID());
        const graphics::SurfaceFrame frame{.surface = view.surface, .ui = &ui};
        graphics::render_frame({&frame, 1});
    }
    u32 changes{0};
    for (size_t i{1}; i < atlas_ids.size(); ++i)
    {
        changes += atlas_ids[i] != atlas_ids[i - 1] ? 1 : 0;
    }
    CHECK(changes > 0);

    editor::ui::imgui_backend::shutdown();
    session.shutdown_and_check();
}

TEST_SUITE_END();
