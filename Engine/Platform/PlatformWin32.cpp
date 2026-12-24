// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "CommonHeaders.h"
#if PRIMAL_PLATFORM_WINDOWS
#include "Core/Log.h"
#include "Input/InputWin32.h"
#include "Platform.h"
#include "PlatformTypes.h"
#include "Utilities/FreeList.h"
#include "Utilities/Vector.h"

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <string>

namespace primal::platform
{

namespace
{
struct WindowInfo
{
    HWND hwnd{nullptr};
    window_event_callback callback{nullptr};
    NativeWindowHandle native{};
    RECT client_area{0, 0, 1920, 1080};
    RECT fullscreen_area{};
    POINT top_left{0, 0};
    DWORD style{WS_VISIBLE};
    bool is_fullscreen{false};
    bool is_closed{false};
    bool is_tracking_mouse{false};
    bool is_text_input_on{false};
    bool confirm_close{false}; // the user's close sends close_requested
    wchar_t high_surrogate{0}; // the first half of a character that WM_CHAR sends in two messages
};

// wparam of the WM_CLOSE that close_window() posts: it closes a window made with confirm_close too. The system and
// other programs send 0.
constexpr WPARAM closed_by_program{1};

utl::free_list<WindowInfo> windows;
bool quit_requested{false};
// set_cursor()'s shape, applied on WM_SETCURSOR over a client area; nullptr hides the pointer.
HCURSOR current_cursor{nullptr};
bool has_cursor_shape{false};
// The text of a text_input event, valid during the callback.
char event_text[8]{};

auto get_from_id(const WindowId id) -> WindowInfo &
{
    assert(windows[id].hwnd);
    return windows[id];
}

auto get_id_from_handle(const HWND handle) -> WindowId
{
    return WindowId{static_cast<id::id_type>(::GetWindowLongPtr(handle, GWLP_USERDATA))};
}

auto get_from_handle(const HWND handle) -> WindowInfo &
{
    return get_from_id(get_id_from_handle(handle));
}

auto to_wide(const char *const utf8) -> std::wstring
{
    if (!utf8 || !*utf8)
    {
        return {};
    }
    const int length{::MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0)};
    if (length <= 0)
    {
        return {};
    }
    std::wstring wide(static_cast<size_t>(length), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide.data(), length);
    wide.resize(static_cast<size_t>(length) - 1); // drop the terminating null
    return wide;
}

auto to_utf8(const wchar_t *const wide, const int length) -> std::string
{
    if (!wide || length <= 0)
    {
        return {};
    }
    const int size{::WideCharToMultiByte(CP_UTF8, 0, wide, length, nullptr, 0, nullptr, nullptr)};
    if (size <= 0)
    {
        return {};
    }
    std::string utf8(static_cast<size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide, length, utf8.data(), size, nullptr, nullptr);
    return utf8;
}

// The window's pointer, wheel, text and focus messages as a WindowEvent; false for any other message.
auto pointer_or_text_event(
    WindowInfo &info,
    const UINT msg,
    const WPARAM wparam,
    const LPARAM lparam,
    WindowEvent &event) -> bool
{
    // Client-area pixels; negative while the mouse is captured outside the window.
    const auto pointer_x = [lparam] { return static_cast<f32>(static_cast<s16>(LOWORD(lparam))); };
    const auto pointer_y = [lparam] { return static_cast<f32>(static_cast<s16>(HIWORD(lparam))); };
    switch (msg)
    {
        case WM_MOUSEMOVE:
            event.type = WindowEvent::Type::mouse_move;
            event.x = pointer_x();
            event.y = pointer_y();
            return true;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONDBLCLK:
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        case WM_XBUTTONUP:
        {
            const bool is_down{
                msg != WM_LBUTTONUP && msg != WM_RBUTTONUP && msg != WM_MBUTTONUP && msg != WM_XBUTTONUP};
            if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_LBUTTONUP)
            {
                event.button = 0;
            }
            else if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK || msg == WM_RBUTTONUP)
            {
                event.button = 1;
            }
            else if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK || msg == WM_MBUTTONUP)
            {
                event.button = 2;
            }
            else
            {
                event.button = GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? 3 : 4;
            }
            event.type = is_down ? WindowEvent::Type::mouse_button_down : WindowEvent::Type::mouse_button_up;
            event.x = pointer_x();
            event.y = pointer_y();
            // Keep the pointer's messages while a button is held outside the window (a drag), until the last one is up.
            if (is_down && !::GetCapture())
            {
                ::SetCapture(info.hwnd);
            }
            else if (
                !is_down && ::GetCapture() == info.hwnd &&
                !(wparam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2)))
            {
                ::ReleaseCapture();
            }
            return true;
        }
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        {
            const f32 notches{static_cast<f32>(GET_WHEEL_DELTA_WPARAM(wparam)) / static_cast<f32>(WHEEL_DELTA)};
            event.type = WindowEvent::Type::mouse_wheel;
            event.wheel_x = msg == WM_MOUSEHWHEEL ? notches : 0.f;
            event.wheel_y = msg == WM_MOUSEWHEEL ? notches : 0.f;
            return true;
        }
        case WM_MOUSELEAVE: event.type = WindowEvent::Type::mouse_left; return true;
        case WM_SETFOCUS: event.type = WindowEvent::Type::focus_gained; return true;
        case WM_KILLFOCUS: event.type = WindowEvent::Type::focus_lost; return true;
        case WM_CHAR:
        {
            const auto unit{static_cast<wchar_t>(wparam)};
            if (!info.is_text_input_on || unit < 0x20 || unit == 0x7f)
            {
                info.high_surrogate = 0;
                return false; // control characters arrive as key events
            }
            if (IS_HIGH_SURROGATE(unit))
            {
                info.high_surrogate = unit;
                return false;
            }
            const wchar_t pair[2]{info.high_surrogate, unit};
            const bool is_pair{IS_LOW_SURROGATE(unit) && info.high_surrogate != 0};
            info.high_surrogate = 0;
            if (IS_LOW_SURROGATE(unit) && !is_pair)
            {
                return false; // half a character
            }
            const std::string utf8{is_pair ? to_utf8(&pair[0], 2) : to_utf8(&unit, 1)};
            if (utf8.empty() || utf8.size() >= sizeof(event_text))
            {
                return false;
            }
            std::memcpy(&event_text[0], utf8.data(), utf8.size());
            event_text[utf8.size()] = '\0';
            event.type = WindowEvent::Type::text_input;
            event.text = &event_text[0];
            return true;
        }
        default: return false;
    }
}

// Asks for WM_MOUSELEAVE (and WM_MOUSEHOVER, which a host uses for child windows).
auto track_mouse(const HWND hwnd) -> void
{
    TRACKMOUSEEVENT tme{};
    tme.cbSize = sizeof(TRACKMOUSEEVENT);
    tme.dwFlags = TME_HOVER | TME_LEAVE;
    tme.dwHoverTime = 10;
    tme.hwndTrack = hwnd;
    ::TrackMouseEvent(&tme);
}

auto is_key_message(const UINT msg) -> bool
{
    return msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP;
}

bool resized{false};

// NOLINTNEXTLINE(modernize-use-trailing-return-type): calling convention (keeps the classic return type, T02)
LRESULT CALLBACK internal_window_proc(const HWND hwnd, const UINT msg, const WPARAM wparam, const LPARAM lparam)
{
    switch (msg)
    {
        case WM_NCCREATE:
        {
            // Put the window id in the user data field of window's data buffer.
            DEBUG_OP(::SetLastError(0));
            const WindowId id{windows.add()};
            windows[id].hwnd = hwnd;
            ::SetWindowLongPtr(hwnd, GWLP_USERDATA, static_cast<LONG_PTR>(id));
            assert(::GetLastError() == 0);
        }
        break;
        case WM_CLOSE:
        {
            // Hide instead of destroying, so the HWND stays valid until remove_window().
            WindowInfo &info{get_from_handle(hwnd)};
            if (info.confirm_close && wparam != closed_by_program)
            {
                if (info.callback)
                {
                    info.callback({.type = WindowEvent::Type::close_requested, .window = get_id_from_handle(hwnd)});
                }
                return 0;
            }
            info.is_closed = true;
            ::ShowWindow(hwnd, SW_HIDE);
            if (info.callback)
            {
                info.callback({.type = WindowEvent::Type::closed, .window = get_id_from_handle(hwnd)});
            }
            return 0;
        }
        case WM_DESTROY: get_from_handle(hwnd).is_closed = true; break;
        case WM_DPICHANGED:
        {
            const RECT &suggested_rect{*reinterpret_cast<const RECT *>(lparam)};
            WindowInfo &info{get_from_handle(hwnd)};
            info.top_left.x = suggested_rect.left;
            info.top_left.y = suggested_rect.top;
            ::SetWindowPos(
                hwnd,
                nullptr,
                suggested_rect.left,
                suggested_rect.top,
                suggested_rect.right - suggested_rect.left,
                suggested_rect.bottom - suggested_rect.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SIZE: resized = (wparam != SIZE_MINIMIZED); break;
        case WM_MOUSEMOVE:
        {
            WindowInfo &info{get_from_handle(hwnd)};
            if (!info.is_tracking_mouse)
            {
                track_mouse(hwnd);
                info.is_tracking_mouse = true;
            }
        }
        break;
        case WM_MOUSELEAVE: get_from_handle(hwnd).is_tracking_mouse = false; break;
        default: break;
    }

    input::process_input_message(msg, wparam, lparam);

    // Collect the event now, but send it last: the callback is allowed to remove this window.
    WindowEvent event{};
    bool has_event{false};

    if (resized && ::GetKeyState(VK_LBUTTON) >= 0)
    {
        WindowInfo &info{get_from_handle(hwnd)};
        assert(info.hwnd);
        ::GetClientRect(info.hwnd, info.is_fullscreen ? &info.fullscreen_area : &info.client_area);
        resized = false;
        event = {.type = WindowEvent::Type::resized, .window = get_id_from_handle(hwnd)};
        has_event = true;
    }
    else if (is_key_message(msg))
    {
        const bool is_down{msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN};
        const bool is_repeat{is_down && (lparam & (1 << 30))};
        const input::InputCode code{input::map_virtual_key(static_cast<u32>(wparam))};
        if (!is_repeat && code != input::InputCode::invalid)
        {
            event = {
                .type = is_down ? WindowEvent::Type::key_down : WindowEvent::Type::key_up,
                .window = get_id_from_handle(hwnd),
            };
            event.key = code;
            event.modifiers = input::modifier_keys();
            has_event = true;
        }
    }
    else if (
        msg != WM_NCCREATE && msg != WM_NCDESTROY && windows.contains(get_id_from_handle(hwnd)) &&
        windows[get_id_from_handle(hwnd)].hwnd == hwnd)
    {
        // The check above: some messages arrive before WM_NCCREATE has given the window its id.
        has_event = pointer_or_text_event(get_from_handle(hwnd), msg, wparam, lparam, event);
        event.window = get_id_from_handle(hwnd);
    }

    const window_event_callback callback{has_event ? get_from_handle(hwnd).callback : nullptr};

    LRESULT result{0};
    // Don't activate the (non-existent) window menu when Alt is pressed, and don't beep on Alt+Enter.
    if ((msg == WM_SYSCOMMAND && wparam == SC_KEYMENU) ||
        (msg == WM_SYSCHAR && wparam == VK_RETURN && (HIWORD(lparam) & KF_ALTDOWN)))
    {
        result = 0;
    }
    else if (msg == WM_SETCURSOR && LOWORD(lparam) == HTCLIENT && has_cursor_shape)
    {
        ::SetCursor(current_cursor);
        result = TRUE;
    }
    else
    {
        result = ::DefWindowProc(hwnd, msg, wparam, lparam);
    }

    if (callback)
    {
        callback(event);
    }
    return result;
}

auto resize_window(const WindowInfo &info, const RECT &area) -> void
{
    // Adjust the window size for correct device size
    RECT window_rect{area};
    ::AdjustWindowRectExForDpi(&window_rect, info.style, FALSE, 0, ::GetDpiForWindow(info.hwnd));

    const s32 width{window_rect.right - window_rect.left};
    const s32 height{window_rect.bottom - window_rect.top};

    ::MoveWindow(info.hwnd, info.top_left.x, info.top_left.y, width, height, true);
}

auto resize_window(const WindowId id, const u32 width, const u32 height) -> void
{
    WindowInfo &info{get_from_id(id)};

    // NOTE: when we host the window in the level editor we just update
    //       the internal data (i.e. the client area dimensions).
    if (info.style & WS_CHILD)
    {
        ::GetClientRect(info.hwnd, &info.client_area);
    }
    else
    {
        // NOTE: we also resize while in fullscreen mode to support the case
        //       when the user changes the screen resolution.
        RECT &area{info.is_fullscreen ? info.fullscreen_area : info.client_area};
        area.bottom = area.top + height;
        area.right = area.left + width;

        resize_window(info, area);
    }
}

auto set_window_fullscreen(const WindowId id, const bool is_fullscreen) -> void
{
    WindowInfo &info{get_from_id(id)};

    if (info.is_fullscreen != is_fullscreen)
    {
        info.is_fullscreen = is_fullscreen;

        if (is_fullscreen)
        {
            // Store the current window dimensions so they can be restored
            // when switching out of fullscreen state.
            ::GetClientRect(info.hwnd, &info.client_area);
            RECT rect;
            ::GetWindowRect(info.hwnd, &rect);
            info.top_left.x = rect.left;
            info.top_left.y = rect.top;
            ::SetWindowLongPtr(info.hwnd, GWL_STYLE, 0);
            ::ShowWindow(info.hwnd, SW_MAXIMIZE);
        }
        else
        {
            ::SetWindowLongPtr(info.hwnd, GWL_STYLE, info.style);
            resize_window(info, info.client_area);
            ::ShowWindow(info.hwnd, SW_SHOWNORMAL);
        }
    }
}

auto is_window_fullscreen(const WindowId id) -> bool
{
    return get_from_id(id).is_fullscreen;
}

auto get_window_handle(const WindowId id) -> window_handle
{
    return &get_from_id(id).native;
}

auto set_window_caption(const WindowId id, const char *const caption) -> void
{
    const WindowInfo &info{get_from_id(id)};
    ::SetWindowTextW(info.hwnd, to_wide(caption).c_str());
}

auto get_window_size(const WindowId id) -> math::u32v4
{
    const WindowInfo &info{get_from_id(id)};
    const RECT &area{info.is_fullscreen ? info.fullscreen_area : info.client_area};
    return {
        static_cast<u32>(area.left),
        static_cast<u32>(area.top),
        static_cast<u32>(area.right),
        static_cast<u32>(area.bottom)};
}

auto get_window_display_scale(const WindowId id) -> f32
{
    return static_cast<f32>(::GetDpiForWindow(get_from_id(id).hwnd)) / 96.0f;
}

auto is_window_closed(const WindowId id) -> bool
{
    return get_from_id(id).is_closed;
}

auto close_window(const WindowId id) -> void
{
    ::PostMessage(get_from_id(id).hwnd, WM_CLOSE, closed_by_program, 0);
}

auto set_window_has_graphics_surface(WindowId, bool) -> void
{
    // Nothing to do: the window class brush paints the background and DXGI presents over it.
}

auto set_window_text_input(const WindowId id, const bool is_on) -> void
{
    WindowInfo &info{get_from_id(id)};
    info.is_text_input_on = is_on;
    info.high_surrogate = 0;
}
}

auto create_window(const WindowInitInfo *const init_info /* = nullptr */) -> Window
{
    HWND parent{(init_info && init_info->parent) ? reinterpret_cast<HWND>(init_info->parent->window) : nullptr};
    assert(!init_info || !init_info->parent || init_info->parent->kind == NativeWindowHandle::Kind::win32);

    // Setup a window class
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = internal_window_proc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = nullptr;
    wc.hIcon = ::LoadIcon(nullptr, IDI_APPLICATION);
    wc.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = ::CreateSolidBrush(RGB(26, 48, 76));
    wc.lpszMenuName = nullptr;
    wc.lpszClassName = L"PrimalWindow";
    wc.hIconSm = ::LoadIcon(nullptr, IDI_APPLICATION);

    // Register the window class
    ::RegisterClassExW(&wc);

    WindowInfo info{};
    info.client_area.right =
        (init_info && init_info->width) ? info.client_area.left + init_info->width : info.client_area.right;
    info.client_area.bottom =
        (init_info && init_info->height) ? info.client_area.top + init_info->height : info.client_area.bottom;
    info.style |= parent ? WS_CHILD : WS_OVERLAPPEDWINDOW;

    const std::wstring caption{to_wide((init_info && init_info->caption) ? init_info->caption : "Primal Game")};
    const s32 left{init_info ? init_info->left : info.top_left.x};
    const s32 top{init_info ? init_info->top : info.top_left.y};
    info.top_left.x = left;
    info.top_left.y = top;
    const s32 width{info.client_area.right - info.client_area.left};
    const s32 height{info.client_area.bottom - info.client_area.top};

    // Create an instance of the window class
    info.hwnd = ::CreateWindowExW(
        0,                                            // extended style
        wc.lpszClassName,                             // window class name
        caption.c_str(),                              // instance title
        info.style & ~static_cast<DWORD>(WS_VISIBLE), // window style; show after DPI-aware sizing
        left,
        top, // initial window position
        width,
        height,   // initial window dimensions
        parent,   // handle to parent window
        nullptr,  // handle to menu
        nullptr,  // intance of this application
        nullptr); // extra creation parameters

    if (info.hwnd)
    {
        info.native = {
            NativeWindowHandle::Kind::win32,
            reinterpret_cast<void *>(::GetModuleHandleW(nullptr)),
            reinterpret_cast<u64>(info.hwnd)};

        const WindowId id{get_id_from_handle(info.hwnd)};
        windows[id] = info;
        resize_window(windows[id], windows[id].client_area);
        ::ShowWindow(info.hwnd, SW_SHOWNORMAL);
        ::UpdateWindow(info.hwnd);
        windows[id].callback = init_info ? init_info->callback : nullptr;
        windows[id].confirm_close = init_info && init_info->confirm_close;

        return Window{id};
    }
    return {};
}

auto remove_window(const WindowId id) -> void
{
    const WindowInfo &info{get_from_id(id)};
    ::DestroyWindow(info.hwnd);
    windows.remove(id);
}

auto executable_directory() -> std::filesystem::path
{
    constexpr u64 max_path_size{32768};
    utl::vector<wchar_t> path_buffer(static_cast<u64>(MAX_PATH));
    while (true)
    {
        ::SetLastError(ERROR_SUCCESS);
        const DWORD length{::GetModuleFileNameW(nullptr, path_buffer.data(), static_cast<DWORD>(path_buffer.size()))};
        const DWORD error{::GetLastError()};
        if (length == 0)
        {
            log::error(log::Category::core, "GetModuleFileNameW failed with error {}.", error);
            return {};
        }
        if (static_cast<size_t>(length) >= path_buffer.size() || error == ERROR_INSUFFICIENT_BUFFER)
        {
            if (path_buffer.size() >= max_path_size)
            {
                log::error(
                    log::Category::core,
                    "GetModuleFileNameW could not fit the executable path in {} characters (error {}).",
                    path_buffer.size(),
                    error);
                return {};
            }
            path_buffer.resize((std::min)(path_buffer.size() * 2, max_path_size));
            continue;
        }
        const std::filesystem::path executable_path{std::wstring{path_buffer.data(), static_cast<size_t>(length)}};
        if (!executable_path.is_absolute())
        {
            log::error(log::Category::core, "The executable path is not absolute.");
            return {};
        }
        return executable_path.parent_path();
    }
}

auto set_current_directory_to_executable_path() -> bool
{
    const std::filesystem::path directory{executable_directory()};
    if (directory.empty())
    {
        return false;
    }
    std::error_code ec;
    std::filesystem::current_path(directory, ec);
    if (ec)
    {
        log::error(log::Category::core, "Could not set the working directory: {}", ec.message());
        return false;
    }
    return true;
}

auto pump_events() -> bool
{
    MSG msg{};
    while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
        if (msg.message == WM_QUIT)
        {
            quit_requested = true;
        }
    }

    return !quit_requested;
}

auto post_quit() -> void
{
    quit_requested = true;
}

auto set_cursor(const CursorShape shape) -> void
{
    LPCTSTR name{IDC_ARROW};
    switch (shape)
    {
        case CursorShape::arrow: name = IDC_ARROW; break;
        case CursorShape::text_input: name = IDC_IBEAM; break;
        case CursorShape::resize_all: name = IDC_SIZEALL; break;
        case CursorShape::resize_ns: name = IDC_SIZENS; break;
        case CursorShape::resize_ew: name = IDC_SIZEWE; break;
        case CursorShape::resize_nesw: name = IDC_SIZENESW; break;
        case CursorShape::resize_nwse: name = IDC_SIZENWSE; break;
        case CursorShape::hand: name = IDC_HAND; break;
        case CursorShape::not_allowed: name = IDC_NO; break;
        case CursorShape::hidden: name = nullptr; break;
    }
    // Shared system cursors: never destroyed.
    current_cursor = name ? ::LoadCursor(nullptr, name) : nullptr;
    has_cursor_shape = true;
    ::SetCursor(current_cursor);
}

auto set_clipboard_text(const char *const text) -> void
{
    const std::wstring wide{to_wide(text)};
    if (!::OpenClipboard(nullptr))
    {
        return;
    }
    ::EmptyClipboard();
    const size_t bytes{(wide.size() + 1) * sizeof(wchar_t)};
    if (const HGLOBAL memory{::GlobalAlloc(GMEM_MOVEABLE, bytes)})
    {
        if (void *const data{::GlobalLock(memory)})
        {
            std::memcpy(data, wide.c_str(), bytes);
            ::GlobalUnlock(memory);
            if (!::SetClipboardData(CF_UNICODETEXT, memory))
            {
                ::GlobalFree(memory); // the clipboard owns it only when the call succeeds
            }
        }
        else
        {
            ::GlobalFree(memory);
        }
    }
    ::CloseClipboard();
}

auto clipboard_text() -> std::string
{
    if (!::OpenClipboard(nullptr))
    {
        return {};
    }
    std::string text;
    if (const HANDLE memory{::GetClipboardData(CF_UNICODETEXT)})
    {
        if (const auto *const data{static_cast<const wchar_t *>(::GlobalLock(memory))})
        {
            text = to_utf8(data, static_cast<int>(std::wcslen(data)));
            ::GlobalUnlock(memory);
        }
    }
    ::CloseClipboard();
    return text;
}

}

#include "IncludeWindowCpp.h"

#endif
