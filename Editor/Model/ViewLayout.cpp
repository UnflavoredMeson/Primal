// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ViewLayout.h"

#include <algorithm>
#include <cmath>

namespace primal::editor::model
{
namespace
{

// The first side's size, in whole pixels. Clamped in pixels too: a clamped share times the size can round to less than
// the minimum.
auto first_size(const f32 share, const f32 extent) -> f32
{
    const f32 available{std::max(extent - splitter_pixels, 0.f)};
    const f32 size{std::floor(available * clamp_split(share, extent))};
    return available < 2.f * min_view_pixels ? size : std::clamp(size, min_view_pixels, available - min_view_pixels);
}

}

auto clamp_split(const f32 share, const f32 extent) -> f32
{
    const f32 available{extent - splitter_pixels};
    if (!std::isfinite(share) || available < 2.f * min_view_pixels)
    {
        return 0.5f;
    }
    const f32 smallest{min_view_pixels / available};
    return std::clamp(share, smallest, 1.f - smallest);
}

auto view_rects(const ViewLayout &layout, const math::v2 size) -> std::array<std::optional<ViewRect>, view_count>
{
    std::array<std::optional<ViewRect>, view_count> rects{};
    if (layout.maximized)
    {
        rects.at(*layout.maximized) = ViewRect{.min = {}, .size = size};
        return rects;
    }
    const math::v2 first{.x = first_size(layout.split_x, size.x), .y = first_size(layout.split_y, size.y)};
    const math::v2 second{.x = first.x + splitter_pixels, .y = first.y + splitter_pixels};
    const math::v2 rest{.x = std::max(size.x - second.x, 0.f), .y = std::max(size.y - second.y, 0.f)};
    rects[0] = ViewRect{.min = {}, .size = first};
    rects[1] = ViewRect{.min = {.x = second.x, .y = 0.f}, .size = {.x = rest.x, .y = first.y}};
    rects[2] = ViewRect{.min = {.x = 0.f, .y = second.y}, .size = {.x = first.x, .y = rest.y}};
    rects[3] = ViewRect{.min = second, .size = rest};
    return rects;
}

auto is_view_shown(const ViewLayout &layout, const u32 view) -> bool
{
    return !layout.maximized || *layout.maximized == view;
}

auto toggle_maximized(ViewLayout &layout, const u32 view) -> void
{
    layout.maximized = layout.maximized == view ? std::nullopt : std::optional{view};
}

}
