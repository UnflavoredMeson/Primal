// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "EngineAPI/Input.h"
#include "Graphics/UiDrawData.h"
#include "ImGuiBackend.h"
#include "Platform/PlatformTypes.h"

#include <doctest.h>
#include <imgui.h>

#include <cstring>

using namespace primal;

// The editor's ImGui backend without a window, a renderer or a GPU.

TEST_SUITE_BEGIN("editor_ui");

TEST_CASE("imgui: a frame without a backend")
{
    ImGuiContext *const context{ImGui::CreateContext()};
    ImGuiIO &io{ImGui::GetIO()};
    io.DisplaySize = ImVec2{640.f, 480.f};
    io.IniFilename = nullptr;
    // A renderer backend that creates textures: ImGui asks for the font atlas through ImTextureData, which nothing
    // here uploads.
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

    ImGui::NewFrame();
    ImGui::ShowDemoWindow();
    ImGui::Render();

    const ImDrawData *const draw_data{ImGui::GetDrawData()};
    REQUIRE(draw_data != nullptr);
    // REQUIRE doesn't stop a test where doctest can't throw: leave too.
    if (draw_data == nullptr)
    {
        return;
    }
    CHECK(draw_data->Valid);
    CHECK(draw_data->TotalVtxCount > 0);

    ImGui::DestroyContext(context);
}

namespace
{

namespace backend = editor::ui::imgui_backend;

// The backend without a window or a renderer: display size from the test hook, no engine textures.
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
};

auto event(const platform::WindowEvent::Type type) -> platform::WindowEvent
{
    platform::WindowEvent e{};
    e.type = type;
    return e;
}

}

TEST_CASE("imgui backend: mouse and keys reach ImGuiIO")
{
    const BackendSession session{};

    platform::WindowEvent move{event(platform::WindowEvent::Type::mouse_move)};
    move.x = 12.f;
    move.y = 34.f;
    backend::on_window_event(move);
    platform::WindowEvent down{event(platform::WindowEvent::Type::mouse_button_down)};
    down.button = 0;
    backend::on_window_event(down);
    platform::WindowEvent key{event(platform::WindowEvent::Type::key_down)};
    key.key = input::InputCode::key_a;
    key.modifiers = input::ModifierKey::left_ctrl;
    backend::on_window_event(key);

    // ImGui trickles its input queue: the key comes a frame after the button.
    backend::new_frame(1.f / 60.f);
    static_cast<void>(backend::render());
    backend::new_frame(1.f / 60.f);
    const ImGuiIO &io{ImGui::GetIO()};
    CHECK(io.MousePos.x == doctest::Approx(12.f));
    CHECK(io.MousePos.y == doctest::Approx(34.f));
    CHECK(io.MouseDown[0]);
    CHECK(ImGui::IsKeyDown(ImGuiKey_A));
    CHECK(io.KeyCtrl);
    static_cast<void>(backend::render());
}

TEST_CASE("imgui backend: UTF-8 text")
{
    const BackendSession session{};

    platform::WindowEvent text{event(platform::WindowEvent::Type::text_input)};
    text.text = "\xc3\xa9\xf0\x9f\x98\x80"; // U+00E9, U+1F600
    backend::on_window_event(text);
    // The characters reach the queue when the frame starts.
    backend::new_frame(1.f / 60.f);

    const ImGuiIO &io{ImGui::GetIO()};
    bool has_e_acute{false};
    bool has_emoji{false};
    for (const ImWchar c : io.InputQueueCharacters)
    {
        has_e_acute |= static_cast<u32>(c) == 0xe9;
        has_emoji |= static_cast<u32>(c) == 0x1f600;
    }
    CHECK(has_e_acute);
    CHECK(has_emoji);
    static_cast<void>(backend::render());
}

TEST_CASE("imgui backend: conversion keeps offsets")
{
    const BackendSession session{};

    backend::new_frame(1.f / 60.f);
    ImGui::ShowDemoWindow();
    const graphics::UiDrawData &ui{backend::render()};
    const ImDrawData *const draw_data{ImGui::GetDrawData()};
    REQUIRE(draw_data != nullptr);
    if (draw_data == nullptr)
    {
        return;
    }
    REQUIRE(ui.lists.size() == static_cast<size_t>(draw_data->CmdLists.Size));
    CHECK(ui.display_size.x == doctest::Approx(draw_data->DisplaySize.x));
    CHECK(ui.display_size.y == doctest::Approx(draw_data->DisplaySize.y));

    for (int l{0}; l < draw_data->CmdLists.Size; ++l)
    {
        const ImDrawList &im_list{*draw_data->CmdLists[l]};
        const graphics::UiDrawList &list{ui.lists[static_cast<size_t>(l)]};
        REQUIRE(list.vertices.size() == static_cast<size_t>(im_list.VtxBuffer.Size));
        REQUIRE(list.indices.size() == static_cast<size_t>(im_list.IdxBuffer.Size));
        CHECK(std::memcmp(list.vertices.data(), im_list.VtxBuffer.Data, list.vertices.size_bytes()) == 0);
        CHECK(std::memcmp(list.indices.data(), im_list.IdxBuffer.Data, list.indices.size_bytes()) == 0);
        REQUIRE(list.commands.size() == static_cast<size_t>(im_list.CmdBuffer.Size));
        for (int c{0}; c < im_list.CmdBuffer.Size; ++c)
        {
            const ImDrawCmd &im_command{im_list.CmdBuffer[c]};
            const graphics::UiDrawCommand &command{list.commands[static_cast<size_t>(c)]};
            CHECK(command.index_offset == im_command.IdxOffset);
            CHECK(command.index_count == im_command.ElemCount);
            CHECK(command.vertex_offset == im_command.VtxOffset);
            CHECK(command.clip_rect.x == doctest::Approx(im_command.ClipRect.x));
            CHECK(command.clip_rect.y == doctest::Approx(im_command.ClipRect.y));
            CHECK(command.clip_rect.z == doctest::Approx(im_command.ClipRect.z));
            CHECK(command.clip_rect.w == doctest::Approx(im_command.ClipRect.w));
        }
    }
}

namespace
{

bool fail_texture_creation{false};
u32 created_textures{0};
u32 removed_textures{0};

auto fake_add_texture(const u8 *const data) -> id::id_type
{
    CHECK(data != nullptr);
    if (fail_texture_creation)
    {
        return id::invalid_id;
    }
    return static_cast<id::id_type>(100 + created_textures++);
}

auto fake_remove_texture(const id::id_type id) -> void
{
    CHECK(id::is_valid(id));
    ++removed_textures;
}

auto has_invalid_texture(const graphics::UiDrawData &ui) -> bool
{
    for (const graphics::UiDrawList &list : ui.lists)
    {
        for (const graphics::UiDrawCommand &command : list.commands)
        {
            if (!id::is_valid(command.texture_id))
            {
                return true;
            }
        }
    }
    return false;
}

}

TEST_CASE("imgui backend: a texture that fails to create is asked for again")
{
    REQUIRE(backend::initialize({.window = {}, .create_textures = true}));
    backend::set_display_size_for_tests(800.f, 600.f, 1.f);
    backend::set_texture_functions_for_tests(&fake_add_texture, &fake_remove_texture);
    created_textures = 0;
    removed_textures = 0;

    // The renderer can't make the atlas: nothing is drawn with it, and ImGui asks again next frame.
    fail_texture_creation = true;
    backend::new_frame(1.f / 60.f);
    ImGui::ShowDemoWindow();
    const graphics::UiDrawData &failed{backend::render()};
    CHECK_FALSE(has_invalid_texture(failed));
    REQUIRE_FALSE(ImGui::GetPlatformIO().Textures.empty());
    CHECK(ImGui::GetPlatformIO().Textures[0]->Status != ImTextureStatus_OK);

    fail_texture_creation = false;
    backend::new_frame(1.f / 60.f);
    ImGui::ShowDemoWindow();
    const graphics::UiDrawData &created{backend::render()};
    CHECK_FALSE(has_invalid_texture(created));
    CHECK(ImGui::GetPlatformIO().Textures[0]->Status == ImTextureStatus_OK);
    CHECK(created_textures >= 1);

    backend::shutdown();
    CHECK(removed_textures == created_textures);
}

TEST_CASE("imgui backend: mouse leave")
{
    const BackendSession session{};

    platform::WindowEvent move{event(platform::WindowEvent::Type::mouse_move)};
    move.x = 5.f;
    move.y = 5.f;
    backend::on_window_event(move);
    backend::on_window_event(event(platform::WindowEvent::Type::mouse_left));
    backend::new_frame(1.f / 60.f);
    CHECK_FALSE(ImGui::IsMousePosValid());
    static_cast<void>(backend::render());
}

TEST_CASE("imgui backend: losing the focus releases held keys and buttons")
{
    const BackendSession session{};

    platform::WindowEvent key{event(platform::WindowEvent::Type::key_down)};
    key.key = input::InputCode::key_a;
    key.modifiers = input::ModifierKey::left_ctrl;
    backend::on_window_event(key);
    backend::new_frame(1.f / 60.f);
    static_cast<void>(backend::render());
    REQUIRE(ImGui::IsKeyDown(ImGuiKey_A));

    // The key's release goes to the other window: ImGui never hears of it.
    backend::on_window_event(event(platform::WindowEvent::Type::focus_lost));
    backend::new_frame(1.f / 60.f);
    CHECK_FALSE(ImGui::IsKeyDown(ImGuiKey_A));
    CHECK_FALSE(ImGui::GetIO().KeyCtrl);
    static_cast<void>(backend::render());
}

TEST_CASE("imgui backend: a window without a size draws nothing and recovers")
{
    const BackendSession session{};

    backend::set_display_size_for_tests(0.f, 0.f, 1.f); // a minimized window
    backend::new_frame(1.f / 60.f);
    ImGui::ShowDemoWindow();
    const graphics::UiDrawData &minimized{backend::render()};
    CHECK(minimized.display_size.x == doctest::Approx(0.f));
    CHECK(minimized.lists.empty());

    backend::set_display_size_for_tests(800.f, 600.f, 1.f);
    backend::new_frame(1.f / 60.f);
    ImGui::ShowDemoWindow();
    CHECK_FALSE(backend::render().lists.empty());
}

TEST_SUITE_END();
