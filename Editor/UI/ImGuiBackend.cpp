// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ImGuiBackend.h"

#include "Common/Id.h"
#include "Core/Log.h"
#include "EngineAPI/Input.h"
#include "Graphics/Renderer.h"
#include "PngFile.h"

#include <imgui.h>

#include <cassert>
#include <cfloat>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace primal::editor::ui::imgui_backend
{
namespace
{

// The texture blob's format field is a DXGI_FORMAT on both backends. UNORM: the font atlas is white with coverage in
// its alpha, and the UI pass takes the colour from the vertices.
constexpr u32 format_r8g8b8a8_unorm{28};

// An ImTextureID with this bit names a surface (surface_image()), not an engine texture.
constexpr ImTextureID surface_bit{ImTextureID{1} << 63U};

struct ConvertedList
{
    std::vector<graphics::UiVertex> vertices;
    std::vector<graphics::ui_index> indices;
    std::vector<graphics::UiDrawCommand> commands;
};

struct State
{
    ImGuiContext *context{nullptr};
    platform::Window window;
    bool create_textures{true};
    bool is_text_input_on{false};
    ImGuiMouseCursor cursor{ImGuiMouseCursor_COUNT}; // the shape last given to the platform
    bool has_test_display{false};
    math::v2 test_display_size{};
    f32 test_scale{1.f};
    std::string clipboard; // what Platform_GetClipboardTextFn returned last
    add_texture_function add_texture{&graphics::add_texture};
    remove_texture_function remove_texture{&graphics::remove_texture};
    std::map<std::filesystem::path, FileImage> file_images;
    std::vector<ConvertedList> converted;
    std::vector<graphics::UiDrawList> lists;
    graphics::UiDrawData draw_data{};
};

State state{};

auto to_imgui_key(const input::InputCode code) -> ImGuiKey
{
    using enum input::InputCode;
    const u32 value{std::to_underlying(code)};
    if (value >= std::to_underlying(key_a) && value <= std::to_underlying(key_z))
    {
        return static_cast<ImGuiKey>(ImGuiKey_A + static_cast<int>(value - std::to_underlying(key_a)));
    }
    if (value >= std::to_underlying(key_0) && value <= std::to_underlying(key_9))
    {
        return static_cast<ImGuiKey>(ImGuiKey_0 + static_cast<int>(value - std::to_underlying(key_0)));
    }
    if (value >= std::to_underlying(key_numpad_0) && value <= std::to_underlying(key_numpad_9))
    {
        return static_cast<ImGuiKey>(ImGuiKey_Keypad0 + static_cast<int>(value - std::to_underlying(key_numpad_0)));
    }
    if (value >= std::to_underlying(key_f1) && value <= std::to_underlying(key_f12))
    {
        return static_cast<ImGuiKey>(ImGuiKey_F1 + static_cast<int>(value - std::to_underlying(key_f1)));
    }
    switch (code)
    {
        case key_backspace: return ImGuiKey_Backspace;
        case key_tab: return ImGuiKey_Tab;
        case key_return: return ImGuiKey_Enter;
        case key_left_shift: return ImGuiKey_LeftShift;
        case key_right_shift: return ImGuiKey_RightShift;
        case key_left_control: return ImGuiKey_LeftCtrl;
        case key_right_control: return ImGuiKey_RightCtrl;
        case key_left_alt: return ImGuiKey_LeftAlt;
        case key_right_alt: return ImGuiKey_RightAlt;
        case key_pause: return ImGuiKey_Pause;
        case key_capslock: return ImGuiKey_CapsLock;
        case key_escape: return ImGuiKey_Escape;
        case key_space: return ImGuiKey_Space;
        case key_page_up: return ImGuiKey_PageUp;
        case key_page_down: return ImGuiKey_PageDown;
        case key_home: return ImGuiKey_Home;
        case key_end: return ImGuiKey_End;
        case key_left: return ImGuiKey_LeftArrow;
        case key_up: return ImGuiKey_UpArrow;
        case key_right: return ImGuiKey_RightArrow;
        case key_down: return ImGuiKey_DownArrow;
        case key_print_screen: return ImGuiKey_PrintScreen;
        case key_insert: return ImGuiKey_Insert;
        case key_delete: return ImGuiKey_Delete;
        case key_multiply: return ImGuiKey_KeypadMultiply;
        case key_add: return ImGuiKey_KeypadAdd;
        case key_subtract: return ImGuiKey_KeypadSubtract;
        case key_decimal: return ImGuiKey_KeypadDecimal;
        case key_divide: return ImGuiKey_KeypadDivide;
        case key_numlock: return ImGuiKey_NumLock;
        case key_scrollock: return ImGuiKey_ScrollLock;
        case key_colon: return ImGuiKey_Semicolon;
        case key_plus: return ImGuiKey_Equal;
        case key_comma: return ImGuiKey_Comma;
        case key_minus: return ImGuiKey_Minus;
        case key_period: return ImGuiKey_Period;
        case key_question: return ImGuiKey_Slash;
        case key_bracket_open: return ImGuiKey_LeftBracket;
        case key_pipe: return ImGuiKey_Backslash;
        case key_bracket_close: return ImGuiKey_RightBracket;
        case key_quote: return ImGuiKey_Apostrophe;
        case key_tilde: return ImGuiKey_GraveAccent;
        default: return ImGuiKey_None; // the generic shift/control/alt come with the modifiers
    }
}

auto to_cursor_shape(const ImGuiMouseCursor cursor) -> platform::CursorShape
{
    using enum platform::CursorShape;
    switch (cursor)
    {
        case ImGuiMouseCursor_None: return hidden;
        case ImGuiMouseCursor_TextInput: return text_input;
        case ImGuiMouseCursor_ResizeAll: return resize_all;
        case ImGuiMouseCursor_ResizeNS: return resize_ns;
        case ImGuiMouseCursor_ResizeEW: return resize_ew;
        case ImGuiMouseCursor_ResizeNESW: return resize_nesw;
        case ImGuiMouseCursor_ResizeNWSE: return resize_nwse;
        case ImGuiMouseCursor_Hand: return hand;
        case ImGuiMouseCursor_NotAllowed: return not_allowed;
        default: return arrow;
    }
}

// Pixels as an engine texture blob (one RGBA8 image, no mips), for the caller to fill at blob_header_size.
constexpr size_t blob_header_size{8 * sizeof(u32)};
auto empty_texture_blob(const u32 width, const u32 height) -> std::vector<u8>
{
    const u32 row_pitch{width * 4};
    const u32 header[]{width, height, 1, 0, 1, format_r8g8b8a8_unorm, row_pitch, row_pitch * height};
    static_assert(sizeof(header) == blob_header_size);
    std::vector<u8> blob(sizeof(header) + static_cast<size_t>(row_pitch) * height);
    std::memcpy(blob.data(), &header[0], sizeof(header));
    return blob;
}

auto texture_blob(ImTextureData &texture) -> std::vector<u8>
{
    std::vector<u8> blob{empty_texture_blob(static_cast<u32>(texture.Width), static_cast<u32>(texture.Height))};
    u8 *const pixels{blob.data() + blob_header_size};
    const size_t pixel_count{(blob.size() - blob_header_size) / 4};
    if (texture.Format == ImTextureFormat_RGBA32)
    {
        std::memcpy(pixels, texture.GetPixels(), pixel_count * 4);
    }
    else
    {
        // Alpha8: white with the texel's alpha.
        const auto *const alpha{static_cast<const u8 *>(texture.GetPixels())};
        for (size_t i{0}; i < pixel_count; ++i)
        {
            pixels[i * 4 + 0] = 0xff;
            pixels[i * 4 + 1] = 0xff;
            pixels[i * 4 + 2] = 0xff;
            pixels[i * 4 + 3] = alpha[i];
        }
    }
    return blob;
}

auto destroy_texture(ImTextureData &texture) -> void
{
    if (state.create_textures && texture.GetTexID() != ImTextureID_Invalid)
    {
        state.remove_texture(static_cast<id::id_type>(texture.GetTexID()));
    }
    texture.SetTexID(ImTextureID_Invalid);
    texture.SetStatus(ImTextureStatus_Destroyed);
}

// ImGui's texture requests. An update re-creates the whole texture (atlas updates are rare); the renderer releases
// the old one after the frames that use it.
auto update_texture(ImTextureData &texture) -> void
{
    switch (texture.Status)
    {
        case ImTextureStatus_WantCreate:
        case ImTextureStatus_WantUpdates:
        {
            const ImTextureID previous{texture.GetTexID()};
            ImTextureID created{0};
            if (state.create_textures)
            {
                const std::vector<u8> blob{texture_blob(texture)};
                const id::id_type id{state.add_texture(blob.data())};
                if (!id::is_valid(id))
                {
                    // Keep the request (ImGui asks again next frame) and the previous texture, if any.
                    // A warning, not an error: it repeats every frame until it works, and error() waits for the log.
                    log::warning(
                        log::Category::tools, "Failed to create a {}x{} ImGui texture.", texture.Width, texture.Height);
                    break;
                }
                created = id;
                if (previous != ImTextureID_Invalid)
                {
                    state.remove_texture(static_cast<id::id_type>(previous));
                }
            }
            texture.SetTexID(created);
            texture.SetStatus(ImTextureStatus_OK);
            break;
        }
        case ImTextureStatus_WantDestroy: destroy_texture(texture); break;
        default: break;
    }
}

// ImDrawCmd::GetTexID() without its assert: a texture whose creation failed has no id yet.
auto texture_of(const ImDrawCmd &command) -> ImTextureID
{
    return command.TexRef._TexData ? command.TexRef._TexData->TexID : command.TexRef._TexID;
}

auto convert(const ImDrawData &im_data) -> void
{
    const auto list_count{static_cast<size_t>(im_data.CmdLists.Size)};
    if (state.converted.size() < list_count)
    {
        state.converted.resize(list_count);
    }
    state.lists.clear();
    if (im_data.DisplaySize.x <= 0.f || im_data.DisplaySize.y <= 0.f)
    {
        state.draw_data = {}; // a minimized window: nothing to draw on
        return;
    }
    for (size_t l{0}; l < list_count; ++l)
    {
        const ImDrawList &im_list{*im_data.CmdLists[static_cast<int>(l)]};
        ConvertedList &list{state.converted[l]};

        list.vertices.resize(static_cast<size_t>(im_list.VtxBuffer.Size));
        for (size_t v{0}; v < list.vertices.size(); ++v)
        {
            const ImDrawVert &im_vertex{im_list.VtxBuffer[static_cast<int>(v)]};
            list.vertices[v] = {
                .position = {.x = im_vertex.pos.x, .y = im_vertex.pos.y},
                .uv = {.x = im_vertex.uv.x, .y = im_vertex.uv.y},
                .color = im_vertex.col};
        }
        list.indices.resize(static_cast<size_t>(im_list.IdxBuffer.Size));
        if (!list.indices.empty())
        {
            std::memcpy(list.indices.data(), im_list.IdxBuffer.Data, list.indices.size() * sizeof(graphics::ui_index));
        }

        list.commands.clear();
        for (const ImDrawCmd &im_command : im_list.CmdBuffer)
        {
            if (im_command.UserCallback)
            {
                // ImDrawCallback_ResetRenderState and user callbacks: the renderer runs no code of the UI's.
                assert(im_command.UserCallback == ImGui::GetPlatformIO().DrawCallback_ResetRenderState);
                continue;
            }
            const ImTextureID texture_id{texture_of(im_command)};
            if (texture_id == ImTextureID_Invalid)
            {
                continue; // its texture couldn't be created (update_texture())
            }
            const bool is_surface{(texture_id & surface_bit) != 0};
            const auto id{static_cast<id::id_type>(texture_id & ~surface_bit)};
            list.commands.push_back({
                .clip_rect =
                    {.x = im_command.ClipRect.x,
                     .y = im_command.ClipRect.y,
                     .z = im_command.ClipRect.z,
                     .w = im_command.ClipRect.w},
                .texture_id = is_surface ? id::invalid_id : id,
                .index_offset = im_command.IdxOffset,
                .index_count = im_command.ElemCount,
                .vertex_offset = im_command.VtxOffset,
                .surface_id = is_surface ? id : id::invalid_id,
            });
        }
        state.lists.push_back({.vertices = list.vertices, .indices = list.indices, .commands = list.commands});
    }
    state.draw_data = {
        .lists = state.lists,
        .display_position = {.x = im_data.DisplayPos.x, .y = im_data.DisplayPos.y},
        .display_size = {.x = im_data.DisplaySize.x, .y = im_data.DisplaySize.y},
    };
}

}

auto initialize(const InitInfo &info) -> bool
{
    assert(!state.context);
    IMGUI_CHECKVERSION();
    state.context = ImGui::CreateContext();
    if (!state.context)
    {
        return false;
    }
    state.window = info.window;
    state.create_textures = info.create_textures;

    ImGuiIO &io{ImGui::GetIO()};
    io.BackendPlatformName = "primal";
    io.BackendRendererName = "primal";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures |
                       ImGuiBackendFlags_HasMouseCursors;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    if (!state.window.is_valid())
    {
        io.IniFilename = nullptr;
    }

    ImGuiPlatformIO &platform_io{ImGui::GetPlatformIO()};
    platform_io.Platform_SetClipboardTextFn = [](ImGuiContext *, const char *const text)
    { platform::set_clipboard_text(text); };
    platform_io.Platform_GetClipboardTextFn = [](ImGuiContext *) -> const char *
    {
        state.clipboard = platform::clipboard_text();
        return state.clipboard.c_str();
    };

    ImGui::StyleColorsDark();
    return true;
}

auto shutdown() -> void
{
    if (!state.context)
    {
        return;
    }
    for (ImTextureData *const texture : ImGui::GetPlatformIO().Textures)
    {
        if (texture->RefCount == 1)
        {
            destroy_texture(*texture);
        }
    }
    for (const auto &[file, image] : state.file_images)
    {
        if (state.create_textures && image.width > 0)
        {
            state.remove_texture(static_cast<id::id_type>(image.id));
        }
    }
    if (state.is_text_input_on && state.window.is_valid())
    {
        state.window.stop_text_input();
    }
    ImGui::DestroyContext(state.context);
    state = {};
}

auto on_window_event(const platform::WindowEvent &event) -> void
{
    assert(state.context);
    ImGuiIO &io{ImGui::GetIO()};
    using platform::WindowEvent;
    switch (event.type)
    {
        case WindowEvent::Type::mouse_move: io.AddMousePosEvent(event.x, event.y); break;
        case WindowEvent::Type::mouse_button_down:
        case WindowEvent::Type::mouse_button_up:
            if (event.button < ImGuiMouseButton_COUNT)
            {
                io.AddMouseButtonEvent(
                    static_cast<int>(event.button), event.type == WindowEvent::Type::mouse_button_down);
            }
            break;
        // ImGui scrolls left for a positive x; the platform's positive x is to the right.
        case WindowEvent::Type::mouse_wheel: io.AddMouseWheelEvent(-event.wheel_x, event.wheel_y); break;
        case WindowEvent::Type::mouse_left: io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); break;
        case WindowEvent::Type::focus_gained: io.AddFocusEvent(true); break;
        case WindowEvent::Type::focus_lost: io.AddFocusEvent(false); break;
        case WindowEvent::Type::text_input:
            if (event.text)
            {
                io.AddInputCharactersUTF8(event.text);
            }
            break;
        case WindowEvent::Type::key_down:
        case WindowEvent::Type::key_up:
        {
            const bool is_down{event.type == WindowEvent::Type::key_down};
            io.AddKeyEvent(ImGuiMod_Ctrl, (event.modifiers & input::ModifierKey::ctrl) != 0);
            io.AddKeyEvent(ImGuiMod_Shift, (event.modifiers & input::ModifierKey::shift) != 0);
            io.AddKeyEvent(ImGuiMod_Alt, (event.modifiers & input::ModifierKey::alt) != 0);
            if (const ImGuiKey key{to_imgui_key(event.key)}; key != ImGuiKey_None)
            {
                io.AddKeyEvent(key, is_down);
            }
            break;
        }
        default: break;
    }
}

auto new_frame(const f32 delta_seconds) -> void
{
    assert(state.context);
    ImGuiIO &io{ImGui::GetIO()};
    io.DeltaTime = delta_seconds > 0.f ? delta_seconds : 1.f / 60.f;

    f32 scale{1.f};
    if (state.has_test_display)
    {
        io.DisplaySize = {state.test_display_size.x, state.test_display_size.y};
        scale = state.test_scale;
    }
    else if (state.window.is_valid())
    {
        io.DisplaySize = {static_cast<f32>(state.window.width()), static_cast<f32>(state.window.height())};
        scale = state.window.display_scale();
    }
    ImGui::GetStyle().FontScaleDpi = scale;

    // The previous frame's wishes: text input while a text field has focus, and the cursor shape.
    if (state.window.is_valid())
    {
        if (io.WantTextInput != state.is_text_input_on)
        {
            state.is_text_input_on = io.WantTextInput;
            if (state.is_text_input_on)
            {
                state.window.start_text_input();
            }
            else
            {
                state.window.stop_text_input();
            }
        }
        if (!(io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange))
        {
            const ImGuiMouseCursor cursor{io.MouseDrawCursor ? ImGuiMouseCursor_None : ImGui::GetMouseCursor()};
            if (cursor != state.cursor)
            {
                state.cursor = cursor;
                platform::set_cursor(to_cursor_shape(cursor));
            }
        }
    }

    ImGui::NewFrame();
}

auto render() -> const graphics::UiDrawData &
{
    assert(state.context);
    ImGui::Render();
    const ImDrawData *const im_data{ImGui::GetDrawData()};
    assert(im_data);
    if (im_data->Textures)
    {
        for (ImTextureData *const texture : *im_data->Textures)
        {
            update_texture(*texture);
        }
    }
    convert(*im_data);
    return state.draw_data;
}

auto file_image(const std::filesystem::path &png) -> FileImage
{
    const auto [entry, is_new]{state.file_images.try_emplace(png)};
    FileImage &image{entry->second};
    if (!is_new)
    {
        return image;
    }
    const std::optional<Pixels> pixels{load_png(png)};
    if (!pixels)
    {
        return image;
    }
    id::id_type id{0};
    if (state.create_textures)
    {
        std::vector<u8> blob{empty_texture_blob(pixels->width, pixels->height)};
        std::memcpy(blob.data() + blob_header_size, pixels->rgba.data(), pixels->rgba.size());
        id = state.add_texture(blob.data());
        if (!id::is_valid(id))
        {
            log::warning(log::Category::editor, "Failed to create a {}x{} picture.", pixels->width, pixels->height);
            return image;
        }
    }
    image = {.id = id, .width = pixels->width, .height = pixels->height};
    return image;
}

auto surface_image(const graphics::Surface surface) -> ImTextureID
{
    return surface.is_valid() ? surface_bit | static_cast<ImTextureID>(surface.get_id()) : ImTextureID_Invalid;
}

auto set_texture_functions_for_tests(const add_texture_function add, const remove_texture_function remove) -> void
{
    state.add_texture = add;
    state.remove_texture = remove;
}

auto set_display_size_for_tests(const f32 width, const f32 height, const f32 scale) -> void
{
    state.has_test_display = true;
    state.test_display_size = {.x = width, .y = height};
    state.test_scale = scale;
}

}
