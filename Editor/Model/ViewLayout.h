// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "EditorCamera.h"
#include "Utilities/MathTypes.h"

#include <array>
#include <optional>

// The four views of the viewport panel: where they are and what they show. The settings file keeps it.
namespace primal::editor::model
{

inline constexpr u32 view_count{4};
// No view is smaller than this, in either direction, while the panel has the room.
inline constexpr f32 min_view_pixels{64.f};
// Between two views.
inline constexpr f32 splitter_pixels{1.f};

// The views are in the order top left, top right, bottom left, bottom right.
struct ViewLayout
{
    // The first column's share of the width and the first row's of the height.
    f32 split_x{0.5f};
    f32 split_y{0.5f};
    std::optional<u32> maximized; // the view that has the panel to itself
    std::array<ViewKind, view_count> kinds{ViewKind::top, ViewKind::front, ViewKind::left, ViewKind::perspective};

    auto operator==(const ViewLayout &) const -> bool = default;
};

struct ViewRect
{
    math::v2 min;
    math::v2 size;
};

// The nearest share that leaves both sides min_view_pixels; 0.5 where nothing does, or for one that isn't finite.
[[nodiscard]] auto clamp_split(f32 share, f32 extent) -> f32;
// In pixels from the area's top-left corner, nothing for a view that isn't shown.
[[nodiscard]] auto view_rects(const ViewLayout &layout, math::v2 size)
    -> std::array<std::optional<ViewRect>, view_count>;
[[nodiscard]] auto is_view_shown(const ViewLayout &layout, u32 view) -> bool;
auto toggle_maximized(ViewLayout &layout, u32 view) -> void;

}
