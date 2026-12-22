// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"

#include <functional>
#include <span>
#include <vector>

// A surface's picture copied back to the CPU (graphics::request_readback()): thumbnails, tests.
namespace primal::graphics
{

struct ReadbackImage
{
    u32 width{0};
    u32 height{0};
    // RGBA16F half floats, linear, rows tightly packed, top row first. Valid during the callback only.
    std::span<const u16> pixels;
};

using readback_callback = std::function<void(const ReadbackImage &)>;

// The image as RGBA8 in sRGB (alpha stays linear), values clamped to 0..1. Empty for an empty image.
[[nodiscard]] PRIMAL_API auto to_rgba8_srgb(const ReadbackImage &image) -> std::vector<u8>;

}
