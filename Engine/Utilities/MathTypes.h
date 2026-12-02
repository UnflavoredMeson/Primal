// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "../Common/PrimitiveTypes.h"

#include <numbers>

// The math library's constants and storage types: plain structs, for members, components, files and the structs
// shared with HLSL. Calculations load them into math::vec / math::mat (MathSimd.h) and store the result back.
//
// The storage types are the engine's own, with DirectXMath's layout: the same size and alignment as XMFLOAT3,
// XMFLOAT4X4A, ... (MathSimd.h checks that). Matrices are row-major, with members named like HLSL's (_11 is row 1,
// column 1; translation is _41, _42, _43). These are aggregates and remain uninitialized without an initializer.
namespace primal::math
{

constexpr f32 pi{std::numbers::pi_v<f32>};
constexpr f32 inv_pi{1.f / pi};
constexpr f32 half_pi{pi * 0.5f};
constexpr f32 two_pi{2.f * pi};
constexpr f32 inv_two_pi{1.f / two_pi};
constexpr f32 epsilon{1e-5f};
constexpr f32 to_rad{pi * (1.f / 180.f)};
constexpr f32 to_deg{inv_pi * 180.f};

// NOLINTBEGIN(readability-identifier-naming): the math types are lowercase like primitive types,
// and the matrix members are named like HLSL's.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // the aligned types are padded to 16 bytes on purpose (DirectXMath's layout)
#endif
struct v2
{
    f32 x;
    f32 y;
};

struct alignas(16) v2a
{
    f32 x;
    f32 y;
};

struct v3
{
    f32 x;
    f32 y;
    f32 z;
};

struct alignas(16) v3a
{
    f32 x;
    f32 y;
    f32 z;
};

struct v4
{
    f32 x;
    f32 y;
    f32 z;
    f32 w;
};

struct alignas(16) v4a
{
    f32 x;
    f32 y;
    f32 z;
    f32 w;
};

struct u32v2
{
    u32 x;
    u32 y;
};

struct u32v3
{
    u32 x;
    u32 y;
    u32 z;
};

struct u32v4
{
    u32 x;
    u32 y;
    u32 z;
    u32 w;
};

struct s32v2
{
    s32 x;
    s32 y;
};

struct s32v3
{
    s32 x;
    s32 y;
    s32 z;
};

struct s32v4
{
    s32 x;
    s32 y;
    s32 z;
    s32 w;
};

// NOTE: there is no aligned 3x3 matrix (DirectXMath has none either).
struct m3x3
{
    f32 _11, _12, _13;
    f32 _21, _22, _23;
    f32 _31, _32, _33;
};

struct m4x4
{
    f32 _11, _12, _13, _14;
    f32 _21, _22, _23, _24;
    f32 _31, _32, _33, _34;
    f32 _41, _42, _43, _44;
};

struct alignas(16) m4x4a
{
    f32 _11, _12, _13, _14;
    f32 _21, _22, _23, _24;
    f32 _31, _32, _33, _34;
    f32 _41, _42, _43, _44;
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif
// NOLINTEND(readability-identifier-naming)

}
