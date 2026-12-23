// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"
#include "TestSession.h"

#include <doctest.h>

#include <string>
#include <utility>
#include <vector>

#if PRIMAL_PLATFORM_LINUX
#include <SDL3/SDL.h>
#elif PRIMAL_PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

using namespace primal;

// The pointer, text and focus events a window sends, its cursor shapes and the clipboard: what the
// editor's UI needs from the platform layer. The events are made by the test (SDL_PushEvent on Linux, PostMessageW on
// Windows) and must come back through pump_events() and the window's callback.

namespace
{

struct SeenEvent
{
    platform::WindowEvent::Type type{};
    f32 x{0}, y{0};
    u32 button{0};
    f32 wheel_x{0}, wheel_y{0};
    std::string text; // a copy: the event's text is only valid during the callback
};

std::vector<SeenEvent> seen;

auto record_event(const platform::WindowEvent &event) -> void
{
    seen.push_back(
        {.type = event.type,
         .x = event.x,
         .y = event.y,
         .button = event.button,
         .wheel_x = event.wheel_x,
         .wheel_y = event.wheel_y,
         .text = event.text ? event.text : ""});
}

auto count(const platform::WindowEvent::Type type) -> u32
{
    u32 n{0};
    for (const SeenEvent &event : seen)
    {
        n += event.type == type ? 1 : 0;
    }
    return n;
}

auto find(const platform::WindowEvent::Type type) -> const SeenEvent *
{
    for (const SeenEvent &event : seen)
    {
        if (event.type == type)
        {
            return &event;
        }
    }
    return nullptr;
}

auto create_window() -> platform::Window
{
    const platform::WindowInitInfo info{
        .callback = &record_event, .caption = "Window input test", .left = 60, .top = 60, .width = 320, .height = 240};
    const platform::Window window{platform::create_window(&info)};
    REQUIRE_MESSAGE(window.is_valid(), "no window: the tests need a display (X11 or Wayland; Xvfb will do)");
    graphics_test::pump_events();
    seen.clear();
    return window;
}

#if PRIMAL_PLATFORM_LINUX
// The SDL window behind an engine window, found by its native handle.
auto sdl_window_of(const platform::Window window) -> SDL_Window *
{
    const platform::NativeWindowHandle *const handle{window.handle()};
    int count{0};
    SDL_Window **const sdl_windows{::SDL_GetWindows(&count)};
    SDL_Window *found{nullptr};
    for (int i{0}; i < count && !found; ++i)
    {
        const SDL_PropertiesID props{::SDL_GetWindowProperties(sdl_windows[i])};
        const u64 x11{static_cast<u64>(::SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0))};
        const u64 wayland{
            reinterpret_cast<u64>(::SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr))};
        if ((x11 && x11 == handle->window) || (wayland && wayland == handle->window))
        {
            found = sdl_windows[i];
        }
    }
    ::SDL_free(sdl_windows);
    REQUIRE(found != nullptr);
    return found;
}

auto push(SDL_Event event) -> void
{
    REQUIRE(::SDL_PushEvent(&event));
}

auto pixels_per_point(const platform::Window window) -> f32
{
    return ::SDL_GetWindowPixelDensity(sdl_window_of(window));
}

// Positions are in points, as SDL reports them.
auto inject_mouse_move(const platform::Window window, const f32 x, const f32 y) -> void
{
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = ::SDL_GetWindowID(sdl_window_of(window));
    e.motion.x = x;
    e.motion.y = y;
    push(e);
}

auto inject_left_click(const platform::Window window) -> void
{
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.windowID = ::SDL_GetWindowID(sdl_window_of(window));
    e.button.button = SDL_BUTTON_LEFT;
    e.button.down = true;
    push(e);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.down = false;
    push(e);
}

auto inject_wheel_up(const platform::Window window) -> void
{
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.windowID = ::SDL_GetWindowID(sdl_window_of(window));
    e.wheel.y = 1.f;
    e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
    push(e);
}

// A wheel turned away from the user while the system's natural scrolling is on: SDL reports the already-flipped value
// and says so in `direction`.
auto inject_flipped_wheel(const platform::Window window, const f32 y) -> void
{
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.windowID = ::SDL_GetWindowID(sdl_window_of(window));
    e.wheel.y = y;
    e.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    push(e);
}

auto inject_text(const platform::Window window, const char *const text) -> void
{
    SDL_Event e{};
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.windowID = ::SDL_GetWindowID(sdl_window_of(window));
    e.text.text = text; // a string literal: valid until the event is read
    push(e);
}

auto inject_window_event(const platform::Window window, const SDL_EventType type) -> void
{
    SDL_Event e{};
    e.type = type;
    e.window.windowID = ::SDL_GetWindowID(sdl_window_of(window));
    push(e);
}

auto inject_focus_gained(const platform::Window window) -> void
{
    inject_window_event(window, SDL_EVENT_WINDOW_FOCUS_GAINED);
}
auto inject_focus_lost(const platform::Window window) -> void
{
    inject_window_event(window, SDL_EVENT_WINDOW_FOCUS_LOST);
}
auto inject_mouse_leave(const platform::Window window) -> void
{
    inject_window_event(window, SDL_EVENT_WINDOW_MOUSE_LEAVE);
}
#elif PRIMAL_PLATFORM_WINDOWS
auto hwnd_of(const platform::Window window) -> HWND
{
    return reinterpret_cast<HWND>(window.handle()->window);
}

auto post(const platform::Window window, const UINT msg, const WPARAM wparam, const LPARAM lparam) -> void
{
    REQUIRE(::PostMessageW(hwnd_of(window), msg, wparam, lparam));
}

// Win32 reports client-area pixels.
auto pixels_per_point(const platform::Window) -> f32
{
    return 1.f;
}

auto inject_mouse_move(const platform::Window window, const f32 x, const f32 y) -> void
{
    post(window, WM_MOUSEMOVE, 0, MAKELPARAM(static_cast<int>(x), static_cast<int>(y)));
}

auto inject_left_click(const platform::Window window) -> void
{
    post(window, WM_LBUTTONDOWN, MK_LBUTTON, 0);
    post(window, WM_LBUTTONUP, 0, 0);
}

auto inject_wheel_up(const platform::Window window) -> void
{
    post(window, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
}

// UTF-8 → UTF-16 → one WM_CHAR per code unit, as the system sends them (a surrogate pair is two).
auto inject_text(const platform::Window window, const char *const text) -> void
{
    wchar_t wide[32]{};
    const int length{::MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 32)};
    REQUIRE(length > 0);
    for (int i{0}; i < length - 1; ++i)
    {
        post(window, WM_CHAR, static_cast<WPARAM>(wide[i]), 0);
    }
}

auto inject_focus_gained(const platform::Window window) -> void
{
    post(window, WM_SETFOCUS, 0, 0);
}
auto inject_focus_lost(const platform::Window window) -> void
{
    post(window, WM_KILLFOCUS, 0, 0);
}
auto inject_mouse_leave(const platform::Window window) -> void
{
    post(window, WM_MOUSELEAVE, 0, 0);
}
#endif

}

TEST_SUITE_BEGIN("platform::Window input");

TEST_CASE("mouse events reach the callback")
{
    const platform::Window window{create_window()};
    const f32 scale{pixels_per_point(window)};

    inject_mouse_move(window, 10.f, 20.f);
    inject_left_click(window);
    inject_wheel_up(window);
    CHECK(graphics_test::pump_events_until([] { return count(platform::WindowEvent::Type::mouse_wheel) > 0; }));

    const SeenEvent *const move{find(platform::WindowEvent::Type::mouse_move)};
    REQUIRE(move != nullptr);
    CHECK(move->x == doctest::Approx(10.f * scale));
    CHECK(move->y == doctest::Approx(20.f * scale));
    const SeenEvent *const down{find(platform::WindowEvent::Type::mouse_button_down)};
    REQUIRE(down != nullptr);
    CHECK(down->button == 0);
    const SeenEvent *const up{find(platform::WindowEvent::Type::mouse_button_up)};
    REQUIRE(up != nullptr);
    CHECK(up->button == 0);
    const SeenEvent *const wheel{find(platform::WindowEvent::Type::mouse_wheel)};
    REQUIRE(wheel != nullptr);
    CHECK(wheel->wheel_y == doctest::Approx(1.f));
    CHECK(wheel->wheel_x == doctest::Approx(0.f));

    platform::remove_window(window.get_id());
    graphics_test::pump_events();
}

#if PRIMAL_PLATFORM_LINUX
TEST_CASE("the wheel keeps the system's scroll direction")
{
    const platform::Window window{create_window()};

    // Natural scrolling is the user's setting: the event keeps SDL's value, as every other program sees it.
    inject_flipped_wheel(window, -1.f);
    CHECK(graphics_test::pump_events_until([] { return count(platform::WindowEvent::Type::mouse_wheel) > 0; }));
    const SeenEvent *const wheel{find(platform::WindowEvent::Type::mouse_wheel)};
    REQUIRE(wheel != nullptr);
    CHECK(wheel->wheel_y == doctest::Approx(-1.f));

    platform::remove_window(window.get_id());
    graphics_test::pump_events();
}
#endif

TEST_CASE("text events carry UTF-8, only while text input is on")
{
    const platform::Window window{create_window()};
    // "é" and U+1F600 (a surrogate pair in UTF-16).
    constexpr const char *text{"\xc3\xa9\xf0\x9f\x98\x80"};

    window.start_text_input();
    inject_text(window, text);
    CHECK(graphics_test::pump_events_until([] { return count(platform::WindowEvent::Type::text_input) > 0; }));
    std::string received;
    for (const SeenEvent &event : seen)
    {
        if (event.type == platform::WindowEvent::Type::text_input)
        {
            received += event.text;
        }
    }
    CHECK(received == text);

    window.stop_text_input();
    seen.clear();
    inject_text(window, text);
    graphics_test::pump_events();
    graphics_test::pump_events();
    CHECK(count(platform::WindowEvent::Type::text_input) == 0);

    platform::remove_window(window.get_id());
    graphics_test::pump_events();
}

TEST_CASE("focus and leave events")
{
    const platform::Window window{create_window()};

    inject_focus_gained(window);
    inject_focus_lost(window);
    inject_mouse_leave(window);
    CHECK(graphics_test::pump_events_until([] { return count(platform::WindowEvent::Type::mouse_left) > 0; }));
    CHECK(count(platform::WindowEvent::Type::focus_gained) >= 1);
    CHECK(count(platform::WindowEvent::Type::focus_lost) >= 1);

    platform::remove_window(window.get_id());
    graphics_test::pump_events();
}

TEST_CASE("cursor shapes can be set")
{
    const platform::Window window{create_window()};
    for (u32 shape{0}; shape <= std::to_underlying(platform::CursorShape::hidden); ++shape)
    {
        platform::set_cursor(static_cast<platform::CursorShape>(shape));
        graphics_test::pump_events();
    }
    platform::set_cursor(platform::CursorShape::arrow);
    CHECK(window.is_valid());

    platform::remove_window(window.get_id());
    graphics_test::pump_events();
}

TEST_CASE("clipboard round trip")
{
    const platform::Window window{create_window()};
    constexpr const char *text{"Primal \xe2\x9c\x93"};

    platform::set_clipboard_text(text);
    const std::string read{platform::clipboard_text()};
    if (read.empty())
    {
        // Some virtual displays (Xvfb without a clipboard manager) keep nothing.
        MESSAGE("the display kept no clipboard text; skipped");
    }
    else
    {
        CHECK(read == text);
    }

    platform::remove_window(window.get_id());
    graphics_test::pump_events();
}

TEST_CASE("a window made with confirm_close asks before it closes")
{
    // The user's close: the window manager's request on Linux, WM_CLOSE on Windows.
    const auto close_like_the_user{[](const platform::Window window)
                                   {
#if PRIMAL_PLATFORM_LINUX
                                       SDL_Event event{};
                                       event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
                                       event.window.windowID = ::SDL_GetWindowID(sdl_window_of(window));
                                       push(event);
#else
                                       post(window, WM_CLOSE, 0, 0);
#endif
                                   }};
    using platform::WindowEvent;
    const platform::WindowInitInfo info{
        .callback = &record_event,
        .caption = "Close test",
        .left = 60,
        .top = 60,
        .width = 320,
        .height = 240,
        .confirm_close = true};
    const platform::Window window{platform::create_window(&info)};
    REQUIRE(window.is_valid());
    graphics_test::pump_events();
    seen.clear();

    close_like_the_user(window);
    CHECK(graphics_test::pump_events_until([] { return count(WindowEvent::Type::close_requested) == 1; }));
    CHECK_FALSE(window.is_closed());
    CHECK(count(WindowEvent::Type::closed) == 0);

    // The program's close() isn't asked about, also with a request of the user's in front of it.
    close_like_the_user(window);
    window.close();
    CHECK(graphics_test::pump_events_until([] { return count(WindowEvent::Type::closed) == 1; }));
    CHECK(window.is_closed());
    CHECK(count(WindowEvent::Type::close_requested) == 2);
    platform::remove_window(window.get_id());

    const platform::Window plain{create_window()};
    close_like_the_user(plain);
    CHECK(graphics_test::pump_events_until([] { return count(WindowEvent::Type::closed) == 1; }));
    CHECK(count(WindowEvent::Type::close_requested) == 0);
    platform::remove_window(plain.get_id());
    graphics_test::pump_events();
}

#if PRIMAL_PLATFORM_WINDOWS
TEST_CASE("the mouse stays captured until the last button is up")
{
    const platform::Window window{create_window()};

    post(window, WM_LBUTTONDOWN, MK_LBUTTON, 0);
    post(window, WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, 0);
    post(window, WM_RBUTTONUP, MK_LBUTTON, 0);
    CHECK(graphics_test::pump_events_until([] { return count(platform::WindowEvent::Type::mouse_button_up) == 1; }));
    CHECK(::GetCapture() == hwnd_of(window));

    post(window, WM_LBUTTONUP, 0, 0);
    CHECK(graphics_test::pump_events_until([] { return count(platform::WindowEvent::Type::mouse_button_up) == 2; }));
    CHECK(::GetCapture() == nullptr);

    platform::remove_window(window.get_id());
    graphics_test::pump_events();
}
#endif

TEST_SUITE_END();
