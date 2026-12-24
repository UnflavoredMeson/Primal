// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ViewMath.h"

namespace primal::editor::model
{
namespace
{

constexpr f32 min_w{1e-4f};

// (p, 1) times the matrix (row vectors, as the engine's matrices).
auto to_clip(const math::m4x4 &m, const math::v3 p) -> math::v4
{
    return {
        .x = p.x * m._11 + p.y * m._21 + p.z * m._31 + m._41,
        .y = p.x * m._12 + p.y * m._22 + p.z * m._32 + m._42,
        .z = p.x * m._13 + p.y * m._23 + p.z * m._33 + m._43,
        .w = p.x * m._14 + p.y * m._24 + p.z * m._34 + m._44,
    };
}

auto to_pixels(const math::v4 clip, const math::v2 size) -> math::v2
{
    const f32 x{clip.x / clip.w};
    const f32 y{clip.y / clip.w};
    return {.x = (x * 0.5f + 0.5f) * size.x, .y = (0.5f - y * 0.5f) * size.y};
}

auto lerp(const math::v4 a, const math::v4 b, const f32 t) -> math::v4
{
    return {
        .x = a.x + (b.x - a.x) * t, .y = a.y + (b.y - a.y) * t, .z = a.z + (b.z - a.z) * t, .w = a.w + (b.w - a.w) * t};
}

}

auto project_point(const math::m4x4 &view_projection, const math::v3 world, const math::v2 size)
    -> std::optional<math::v2>
{
    const math::v4 clip{to_clip(view_projection, world)};
    if (clip.w <= min_w)
    {
        return std::nullopt;
    }
    return to_pixels(clip, size);
}

auto project_line(const math::m4x4 &view_projection, const math::v3 a, const math::v3 b, const math::v2 size)
    -> std::optional<std::array<math::v2, 2>>
{
    math::v4 ca{to_clip(view_projection, a)};
    math::v4 cb{to_clip(view_projection, b)};
    const bool a_visible{ca.w >= min_w};
    const bool b_visible{cb.w >= min_w};
    if (!a_visible && !b_visible)
    {
        return std::nullopt;
    }
    if (!a_visible)
    {
        ca = lerp(ca, cb, (min_w - ca.w) / (cb.w - ca.w));
    }
    else if (!b_visible)
    {
        cb = lerp(cb, ca, (min_w - cb.w) / (ca.w - cb.w));
    }
    return std::array{to_pixels(ca, size), to_pixels(cb, size)};
}

}
