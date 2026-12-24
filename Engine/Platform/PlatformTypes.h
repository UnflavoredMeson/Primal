// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "EngineAPI/Input.h"
#include "Window.h"

#include <string>

#if PRIMAL_PLATFORM_WINDOWS
// NOTE: kept so code that relied on PlatformTypes.h pulling in Windows.h keeps compiling.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace primal::platform
{

// Opaque native window handle. Graphics backends create their surfaces from this (an HWND for
// DXGI, or a VkSurfaceKHR via VK_KHR_win32/xlib/wayland_surface), never from SDL objects, so
// windows created by a host application (the editor) work the same way.
// NOTE: Window::handle() points into the platform's window list: copy the struct if it's needed
//       after the next create_window()/remove_window().
struct NativeWindowHandle
{
    enum class Kind : u32
    {
        none,
        win32,   // display: HINSTANCE,   window: HWND
        x11,     // display: Display*,    window: X11 Window (XID)
        wayland, // display: wl_display*, window: wl_surface*
    };

    Kind kind{Kind::none};
    void *display{nullptr};
    u64 window{0}; // the handle/pointer value cast to u64
};

using window_handle = const NativeWindowHandle *;

struct WindowEvent
{
    enum class Type : u32
    {
        closed,          // the user asked to close the window (it's hidden; call remove_window() to destroy it)
        close_requested, // the user asked to close a window made with confirm_close (it stays open)
        resized,         // the client area changed size (sent once a drag-resize finishes)
        key_down,        // key repeats update the input state but aren't sent as events
        key_up,
        mouse_move,        // x, y
        mouse_button_down, // button
        mouse_button_up,   // button
        mouse_wheel,       // wheel_x, wheel_y
        mouse_left,        // the pointer left the window's client area
        text_input,        // text (only between Window::start_text_input() and stop_text_input())
        focus_gained,
        focus_lost,
    };

    Type type{};
    WindowId window{id::invalid_id};
    input::InputCode key{}; // key_down / key_up
    u32 modifiers{0};       // input::ModifierKey::Key flags (key_down / key_up)
    // The pointer in the window's client area, in pixels (mouse_move). Outside it while a button is held (a drag).
    f32 x{0};
    f32 y{0};
    u32 button{0}; // 0 left, 1 right, 2 middle, 3 and 4 the side buttons (mouse_button_down / mouse_button_up)
    // Wheel notches as the system reports them, so natural scrolling is already applied: a positive y scrolls the
    // content down, towards its top; a positive x is to the right (mouse_wheel).
    f32 wheel_x{0};
    f32 wheel_y{0};
    const char *text{nullptr}; // UTF-8, valid only during the callback (text_input)
};

// The pointer's shapes (set_cursor()).
enum class CursorShape : u32
{
    arrow,
    text_input,
    resize_all,
    resize_ns,
    resize_ew,
    resize_nesw,
    resize_nwse,
    hand,
    not_allowed,
    hidden, // keep it last: the shapes before it each have a system cursor
};

// Called from pump_events() (or the host's message loop for parented windows).
// It's safe to remove the window, or any other window, from the callback.
using window_event_callback = auto (*)(const WindowEvent &) -> void;

struct WindowInitInfo
{
    window_event_callback callback{nullptr};
    window_handle parent{nullptr}; // host window for a child window (editor viewport)
    const char *caption{nullptr};  // UTF-8
    s32 left{0};
    s32 top{0};
    s32 width{1920};
    s32 height{1080};
    // The user's close (the title bar's button, Alt+F4) sends close_requested and leaves the window open, instead of
    // hiding it and sending closed. Window::close() still closes it.
    bool confirm_close{false};
};

// Processes all pending window and input events. Returns false once a quit was requested.
PRIMAL_API auto pump_events() -> bool;

// Asks the application to quit: pump_events() returns false from now on (like PostQuitMessage).
PRIMAL_API auto post_quit() -> void;

// The pointer's shape over every window of the application.
PRIMAL_API auto set_cursor(CursorShape shape) -> void;

// The system clipboard's text, UTF-8. clipboard_text() is empty when the clipboard holds no text.
PRIMAL_API auto set_clipboard_text(const char *text) -> void;
[[nodiscard]] PRIMAL_API auto clipboard_text() -> std::string;
}
