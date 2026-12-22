// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

#include <span>

// A frame of user interface (SurfaceFrame::ui): triangles with a texture and a clip rectangle each, drawn over a
// surface after the post-processing. Any UI library's draw lists convert to it (the editor's: Dear ImGui); the
// renderer knows none of them.
namespace primal::graphics
{

// 20 bytes, like ImGui's ImDrawVert. The color is RGBA8 with R in the low byte, in sRGB; it multiplies the texture.
struct UiVertex
{
    math::v2 position; // pixels, in the same space as UiDrawData::display_position
    math::v2 uv;
    u32 color;
};
static_assert(sizeof(UiVertex) == 20);

using ui_index = u16;

struct UiDrawCommand
{
    // Left, top, right and bottom, in the vertices' space. The right and the bottom are exclusive.
    math::v4 clip_rect{};
    id::id_type texture_id{id::invalid_id}; // a graphics::add_texture() id; must be valid unless surface_id is
    u32 index_offset{0};                    // into the list's indices
    u32 index_count{0};
    u32 vertex_offset{0}; // added to each index (lists with more than 65,536 vertices)
    // Valid: samples this offscreen surface's picture instead of texture_id. Skipped when it isn't one (any more), or
    // when it's the surface being drawn.
    id::id_type surface_id{id::invalid_id};
};

struct UiDrawList
{
    std::span<const UiVertex> vertices;
    std::span<const ui_index> indices;
    std::span<const UiDrawCommand> commands;
};

// The lists are drawn in order. The data must stay valid until render_frame() returns, which copies it.
struct UiDrawData
{
    std::span<const UiDrawList> lists;
    math::v2 display_position{}; // the point of the vertices' space at the surface's top-left corner
    math::v2 display_size{};     // in pixels; (0, 0): the surface's size
};

}
