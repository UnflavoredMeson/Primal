// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Graphics/Renderer.h"
#include "Utilities/MathTypes.h"

#include <span>

// A panel that is a picture: an offscreen surface with lines over it, and the mouse and keys on it.
namespace primal::editor::ui
{

// What the panel has left, in pixels.
[[nodiscard]] auto content_size() -> math::v2;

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
    math::v2 mouse_delta{}; // while dragging
    f32 wheel{0.f};         // while hovered or dragging; positive away from the user
    math::v3 move{};        // while dragging: D/A, E/Q and W/S, each -1, 0 or 1
};

// Draws the surface's picture (nothing for an invalid surface) with the lines over it, clipped to it.
[[nodiscard]] auto canvas(const char *id, graphics::Surface surface, math::v2 size, std::span<const CanvasLine> lines)
    -> CanvasInput;

}
