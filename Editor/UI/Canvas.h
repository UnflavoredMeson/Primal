// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Graphics/Renderer.h"
#include "Utilities/MathTypes.h"

#include <span>
#include <string_view>

// A panel that is a picture: an offscreen surface with lines over it, and the mouse and keys on it.
namespace primal::editor::ui
{

// What the panel has left, in pixels.
[[nodiscard]] auto content_size() -> math::v2;
// Where the next widget goes, in the screen's pixels.
[[nodiscard]] auto content_origin() -> math::v2;
// The next widget goes there.
auto set_content_origin(math::v2 origin) -> void;
// The widgets until end_overlay() go over the last canvas, `offset` from its corner. They take the mouse from it and
// don't show outside of it. `id` tells the overlays of several canvases apart.
auto begin_overlay(const char *id, math::v2 origin, math::v2 size, math::v2 offset) -> void;
auto end_overlay() -> math::v2; // the size of what was drawn

// A line in the canvas's pixels, from its top-left corner.
struct CanvasLine
{
    math::v2 a;
    math::v2 b;
    u32 color; // ui::color()
    f32 thickness;
};

// The user's input on a canvas. A drag belongs to the canvas until the button is up, wherever the mouse goes.
struct CanvasInput
{
    bool is_hovered{false};
    bool is_dragging{false};
    bool left{false}; // the buttons held in a drag
    bool right{false};
    bool middle{false};
    bool shift{false};
    bool alt{false};
    bool ctrl{false};
    math::v2 mouse{};       // where it is: -1 to 1 across the canvas, y up
    math::v2 mouse_delta{}; // while dragging
    f32 wheel{0.f};         // while hovered or dragging; positive away from the user
    math::v3 move{};        // while dragging: D/A, E/Q and W/S, each -1, 0 or 1
    // The left button went up where it went down, without a drag and without Alt, which is the camera's.
    bool is_clicked{false};
    math::v2 click{}; // where, in pixels from the top-left corner
    // The left button is down or goes up for the second time of a double click.
    bool is_second_press{false};
};

// Draws the surface's picture (nothing for an invalid surface) with the lines over it, clipped to it.
[[nodiscard]] auto canvas(const char *id, graphics::Surface surface, math::v2 size, std::span<const CanvasLine> lines)
    -> CanvasInput;
// A line around the canvas, one pixel wide and inside of it.
auto outline(math::v2 origin, math::v2 size, u32 color) -> void;
// Text on a dark plate over the canvas, which keeps the mouse.
[[nodiscard]] auto text_plate_size(std::string_view text) -> math::v2;
auto text_plate(math::v2 origin, std::string_view text) -> void;

}
