// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Utilities/MathTypes.h"

namespace primal::platform
{

DEFINE_TYPED_ID(WindowId);
struct NativeWindowHandle;

class Window
{
  public:
    constexpr explicit Window(WindowId id)
        : _id{id}
    {
    }
    constexpr Window() = default;
    constexpr auto get_id() const -> WindowId
    {
        return _id;
    }
    constexpr auto is_valid() const -> bool
    {
        return id::is_valid(_id);
    }

    PRIMAL_API auto set_fullscreen(bool is_fullscreen) const -> void;
    PRIMAL_API auto is_fullscreen() const -> bool;
    PRIMAL_API auto handle() const -> const NativeWindowHandle *;
    PRIMAL_API auto set_caption(const char *caption) const -> void; // UTF-8
    PRIMAL_API auto size() const -> math::u32v4;
    // The client dimensions are pixels; this is the separate scale for content in the window.
    PRIMAL_API auto display_scale() const -> f32;
    PRIMAL_API auto resize(u32 width, u32 height) const -> void;
    PRIMAL_API auto width() const -> u32;
    PRIMAL_API auto height() const -> u32;
    PRIMAL_API auto is_closed() const -> bool;
    // Same as the user closing the window: it's hidden and a WindowEvent::Type::closed is sent. Also closes a window
    // made with WindowInitInfo::confirm_close.
    PRIMAL_API auto close() const -> void;
    // Called by the graphics backend when a surface starts/stops presenting to the window.
    // Until then the platform layer paints the window's background itself (Linux/SDL only).
    PRIMAL_API auto set_has_graphics_surface(bool has_surface) const -> void;
    // WindowEvent::Type::text_input events arrive only between these two (an on-screen keyboard or an IME may show
    // meanwhile).
    PRIMAL_API auto start_text_input() const -> void;
    PRIMAL_API auto stop_text_input() const -> void;

  private:
    WindowId _id{id::invalid_id};
};
}
