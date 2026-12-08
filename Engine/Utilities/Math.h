// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"
#include "MathTypes.h"

#include <immintrin.h> // _mm_crc32_u64 (SSE4.2)

#include <bit>
#include <cassert>
#include <cmath>

namespace primal::math
{

[[nodiscard]] constexpr auto is_equal(const f32 a, const f32 b, const f32 eps = epsilon) -> bool
{
    f32 diff{a - b};
    if (diff < 0.f)
    {
        diff = -diff;
    }
    return diff < eps;
}

template <typename T>
[[nodiscard]] constexpr auto clamp(const T value, const T min, const T max) -> T
{
    assert(min <= max);
    return (value < min) ? min : (value > max) ? max : value;
}

template <u32 bits>
[[nodiscard]] constexpr auto pack_unit_float(const f32 f) -> u32
{
    static_assert(bits && bits <= sizeof(u32) * 8);
    assert(f >= 0.f && f <= 1.f);
    constexpr f32 intervals{static_cast<f32>((u32{1} << bits) - 1)};
    return static_cast<u32>(std::round(intervals * f));
}

template <u32 bits>
[[nodiscard]] constexpr auto unpack_to_unit_float(const u32 i) -> f32
{
    static_assert(bits && bits <= sizeof(u32) * 8);
    assert(i < (u32{1} << bits));
    constexpr f32 intervals{static_cast<f32>((u32{1} << bits) - 1)};
    return static_cast<f32>(i) / intervals;
}

template <u32 bits>
[[nodiscard]] constexpr auto pack_float(const f32 f, const f32 min, const f32 max) -> u32
{
    assert(min < max);
    assert(f <= max && f >= min);
    const f32 distance{(f - min) / (max - min)};
    return pack_unit_float<bits>(distance);
}

template <u32 bits>
[[nodiscard]] constexpr auto unpack_to_float(const u32 i, const f32 min, const f32 max) -> f32
{
    assert(min < max);
    return unpack_to_unit_float<bits>(i) * (max - min) + min;
}

// Align by rounding up. Will result in a multiple of 'alignment' that is greater than or equal to 'size'.
template <u64 alignment>
[[nodiscard]] constexpr auto align_size_up(const u64 size) -> u64
{
    static_assert(alignment, "Alignment must be non-zero.");
    constexpr u64 mask{alignment - 1};
    static_assert(!(alignment & mask), "Alignment should be a power of 2.");
    return ((size + mask) & ~mask);
}

// Align by rounding down. Will result in a multiple of 'alignment' that is less than or equal to 'size'.
template <u64 alignment>
[[nodiscard]] constexpr auto align_size_down(const u64 size) -> u64
{
    static_assert(alignment, "Alignment must be non-zero.");
    constexpr u64 mask{alignment - 1};
    static_assert(!(alignment & mask), "Alignment should be a power of 2.");
    return (size & ~mask);
}

// Align by rounding up. Will result in a multiple of 'alignment' that is greater than or equal to 'size'.
[[nodiscard]] constexpr auto align_size_up(const u64 size, const u64 alignment) -> u64
{
    assert(alignment && "Alignment must be non-zero.");
    const u64 mask{alignment - 1};
    assert(!(alignment & mask) && "Alignment should be a power of 2.");
    return ((size + mask) & ~mask);
}

// Align by rounding down. Will result in a multiple of 'alignment' that is less than or equal to 'size'.
[[nodiscard]] constexpr auto align_size_down(const u64 size, const u64 alignment) -> u64
{
    assert(alignment && "Alignment must be non-zero.");
    const u64 mask{alignment - 1};
    assert(!(alignment & mask) && "Alignment should be a power of 2.");
    return (size & ~mask);
}

[[nodiscard]] constexpr auto calc_crc32_u64(const u8 *const data, const u64 size) -> u64
{
    assert(size >= sizeof(u64));
    u64 crc{0};
    const u8 *at{data};
    const u8 *const end{data + align_size_down<sizeof(u64)>(size)};
    while (at < end)
    {
        crc = _mm_crc32_u64(crc, *reinterpret_cast<const u64 *>(at));
        at += sizeof(u64);
    }

    return crc;
}

// Returns ceil(log2(value)): the exact log for powers of two, otherwise rounded up.
// Returns 0 for value 0 and 1.
[[nodiscard]] constexpr auto log2(const u64 value) -> u8
{
    return value ? static_cast<u8>(std::bit_width(value - 1)) : static_cast<u8>(0);
}

constexpr auto to_radians(const math::v3 degrees) -> math::v3
{
    return {.x = degrees.x * to_rad, .y = degrees.y * to_rad, .z = degrees.z * to_rad};
}

constexpr auto to_degrees(const math::v3 radians) -> math::v3
{
    return {.x = radians.x * to_deg, .y = radians.y * to_deg, .z = radians.z * to_deg};
}

// From Euler angles in radians: x is pitch, y is yaw, z is roll; roll is applied first, then pitch, then yaw.
[[nodiscard]] PRIMAL_API auto quat_from_euler(v3 angles) -> v4;

[[nodiscard]] PRIMAL_API auto quat_multiply(v4 first, v4 second) -> v4;

// Rotates a vector by a unit quaternion.
[[nodiscard]] PRIMAL_API auto rotate(v3 vector, v4 quaternion) -> v3;
}
