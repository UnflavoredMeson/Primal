// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Readback.h"

#include "Utilities/MathSimd.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace primal::graphics
{
namespace
{

auto to_u8(const f32 value) -> u8
{
    return static_cast<u8>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f));
}

auto linear_to_srgb(const f32 value) -> f32
{
    const f32 c{std::clamp(value, 0.f, 1.f)};
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
}

}

auto to_rgba8_srgb(const ReadbackImage &image) -> std::vector<u8>
{
    const size_t count{static_cast<size_t>(image.width) * image.height * 4};
    assert(image.pixels.size() >= count);
    std::vector<u8> rgba(std::min(count, image.pixels.size()));
    for (size_t i{0}; i < rgba.size(); ++i)
    {
        const f32 value{math::half_to_float(image.pixels[i])};
        rgba[i] = i % 4 == 3 ? to_u8(value) : to_u8(linear_to_srgb(value));
    }
    return rgba;
}

}
