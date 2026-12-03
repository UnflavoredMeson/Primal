// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

// The SIMD side of the math library: math::vec and math::mat (MathTypes.h) and the functions that work on them.
//
// This header is the only place that names DirectXMath (Tools/check_math_usage.py checks that). The functions forward
// to DirectXMath, so the conventions are DirectXMath's: row vectors (v * M), matrices stored row-major, quaternions
// as (x, y, z, w), and angles in radians.
//
// Storage types (v3, v4, m4x4, ...) are loaded into a vec or mat, worked on, and stored back:
//     const math::vec p{math::load(position)};
//     math::store(result, math::normalize3(p));

#include "../Common/PrimitiveTypes.h"
#include "MathTypes.h"

#include <DirectXMath.h>
#include <DirectXPackedVector.h>

#include <bit>
#include <type_traits>

namespace primal::math
{

// SIMD register types, for calculations. Not for storage: load from and store to the types of MathTypes.h.
using vec = DirectX::XMVECTOR;
using mat = DirectX::XMMATRIX;

// The storage types are the engine's own structs with DirectXMath's layout: load() and store() bit_cast them.
namespace detail
{

template <class Own, class Dxm>
constexpr bool same_layout{sizeof(Own) == sizeof(Dxm) && alignof(Own) == alignof(Dxm)};

static_assert(same_layout<v2, DirectX::XMFLOAT2> && same_layout<v2a, DirectX::XMFLOAT2A>);
static_assert(same_layout<v3, DirectX::XMFLOAT3> && same_layout<v3a, DirectX::XMFLOAT3A>);
static_assert(same_layout<v4, DirectX::XMFLOAT4> && same_layout<v4a, DirectX::XMFLOAT4A>);
static_assert(same_layout<u32v2, DirectX::XMUINT2> && same_layout<u32v3, DirectX::XMUINT3>);
static_assert(same_layout<u32v4, DirectX::XMUINT4> && same_layout<s32v2, DirectX::XMINT2>);
static_assert(same_layout<s32v3, DirectX::XMINT3> && same_layout<s32v4, DirectX::XMINT4>);
static_assert(same_layout<m3x3, DirectX::XMFLOAT3X3> && same_layout<m4x4, DirectX::XMFLOAT4X4>);
static_assert(same_layout<m4x4a, DirectX::XMFLOAT4X4A>);
static_assert(std::is_standard_layout_v<v2> && std::is_trivially_copyable_v<v2>);
static_assert(std::is_standard_layout_v<v2a> && std::is_trivially_copyable_v<v2a>);
static_assert(std::is_standard_layout_v<v3> && std::is_trivially_copyable_v<v3>);
static_assert(std::is_standard_layout_v<v3a> && std::is_trivially_copyable_v<v3a>);
static_assert(std::is_standard_layout_v<v4> && std::is_trivially_copyable_v<v4>);
static_assert(std::is_standard_layout_v<v4a> && std::is_trivially_copyable_v<v4a>);
static_assert(std::is_standard_layout_v<m3x3> && std::is_trivially_copyable_v<m3x3>);
static_assert(std::is_standard_layout_v<m4x4> && std::is_trivially_copyable_v<m4x4>);
static_assert(std::is_standard_layout_v<m4x4a> && std::is_trivially_copyable_v<m4x4a>);

}

// With MSVC, vec is a class type in the global namespace and its operators are functions in namespace DirectX,
// which argument-dependent lookup doesn't find. Make them visible to everything in namespace primal.
#ifndef _XM_NO_XMVECTOR_OVERLOADS_
namespace vec_operators
{

using DirectX::operator+;
using DirectX::operator-;
using DirectX::operator*;
using DirectX::operator/;
using DirectX::operator+=;
using DirectX::operator-=;
using DirectX::operator*=;
using DirectX::operator/=;

}
#endif

// ---- load: storage type -> vec / mat ------------------------------------------------------------------------

[[nodiscard]] inline auto XM_CALLCONV load(const v2 &v) noexcept -> vec
{
    const DirectX::XMFLOAT2 source{std::bit_cast<DirectX::XMFLOAT2>(v)};
    return DirectX::XMLoadFloat2(&source);
}

[[nodiscard]] inline auto XM_CALLCONV load(const v3 &v) noexcept -> vec
{
    const DirectX::XMFLOAT3 source{std::bit_cast<DirectX::XMFLOAT3>(v)};
    return DirectX::XMLoadFloat3(&source);
}

[[nodiscard]] inline auto XM_CALLCONV load(const v3a &v) noexcept -> vec
{
    const DirectX::XMFLOAT3A source{std::bit_cast<DirectX::XMFLOAT3A>(v)};
    return DirectX::XMLoadFloat3A(&source);
}

[[nodiscard]] inline auto XM_CALLCONV load(const v4 &v) noexcept -> vec
{
    const DirectX::XMFLOAT4 source{std::bit_cast<DirectX::XMFLOAT4>(v)};
    return DirectX::XMLoadFloat4(&source);
}

[[nodiscard]] inline auto XM_CALLCONV load(const v4a &v) noexcept -> vec
{
    const DirectX::XMFLOAT4A source{std::bit_cast<DirectX::XMFLOAT4A>(v)};
    return DirectX::XMLoadFloat4A(&source);
}

[[nodiscard]] inline auto XM_CALLCONV load(const m3x3 &m) noexcept -> mat
{
    const DirectX::XMFLOAT3X3 source{std::bit_cast<DirectX::XMFLOAT3X3>(m)};
    return DirectX::XMLoadFloat3x3(&source);
}

[[nodiscard]] inline auto XM_CALLCONV load(const m4x4 &m) noexcept -> mat
{
    const DirectX::XMFLOAT4X4 source{std::bit_cast<DirectX::XMFLOAT4X4>(m)};
    return DirectX::XMLoadFloat4x4(&source);
}

[[nodiscard]] inline auto XM_CALLCONV load(const m4x4a &m) noexcept -> mat
{
    const DirectX::XMFLOAT4X4A source{std::bit_cast<DirectX::XMFLOAT4X4A>(m)};
    return DirectX::XMLoadFloat4x4A(&source);
}

// ---- store: vec / mat -> storage type -----------------------------------------------------------------------

// Stores the x component.
inline auto XM_CALLCONV store(f32 &dst, DirectX::FXMVECTOR v) noexcept -> void
{
    DirectX::XMStoreFloat(&dst, v);
}

inline auto XM_CALLCONV store(v2 &dst, DirectX::FXMVECTOR v) noexcept -> void
{
    DirectX::XMFLOAT2 result;
    DirectX::XMStoreFloat2(&result, v);
    dst = std::bit_cast<v2>(result);
}

inline auto XM_CALLCONV store(v3 &dst, DirectX::FXMVECTOR v) noexcept -> void
{
    DirectX::XMFLOAT3 result;
    DirectX::XMStoreFloat3(&result, v);
    dst = std::bit_cast<v3>(result);
}

inline auto XM_CALLCONV store(v3a &dst, DirectX::FXMVECTOR v) noexcept -> void
{
    DirectX::XMFLOAT3A result;
    DirectX::XMStoreFloat3A(&result, v);
    dst = std::bit_cast<v3a>(result);
}

inline auto XM_CALLCONV store(v4 &dst, DirectX::FXMVECTOR v) noexcept -> void
{
    DirectX::XMFLOAT4 result;
    DirectX::XMStoreFloat4(&result, v);
    dst = std::bit_cast<v4>(result);
}

inline auto XM_CALLCONV store(v4a &dst, DirectX::FXMVECTOR v) noexcept -> void
{
    DirectX::XMFLOAT4A result;
    DirectX::XMStoreFloat4A(&result, v);
    dst = std::bit_cast<v4a>(result);
}

inline auto XM_CALLCONV store(m4x4 &dst, DirectX::FXMMATRIX m) noexcept -> void
{
    DirectX::XMFLOAT4X4 result;
    DirectX::XMStoreFloat4x4(&result, m);
    dst = std::bit_cast<m4x4>(result);
}

inline auto XM_CALLCONV store(m4x4a &dst, DirectX::FXMMATRIX m) noexcept -> void
{
    DirectX::XMFLOAT4X4A result;
    DirectX::XMStoreFloat4x4A(&result, m);
    dst = std::bit_cast<m4x4a>(result);
}

[[nodiscard]] inline auto XM_CALLCONV to_v3(DirectX::FXMVECTOR v) noexcept -> v3
{
    v3 result;
    store(result, v);
    return result;
}

[[nodiscard]] inline auto XM_CALLCONV to_v4(DirectX::FXMVECTOR v) noexcept -> v4
{
    v4 result;
    store(result, v);
    return result;
}

// ---- vectors ------------------------------------------------------------------------------------------------

[[nodiscard]] inline auto XM_CALLCONV vec_zero() noexcept -> vec
{
    return DirectX::XMVectorZero();
}

[[nodiscard]] inline auto XM_CALLCONV vec_set(const f32 x, const f32 y, const f32 z, const f32 w) noexcept -> vec
{
    return DirectX::XMVectorSet(x, y, z, w);
}

// All four components set to 'value'.
[[nodiscard]] inline auto XM_CALLCONV vec_replicate(const f32 value) noexcept -> vec
{
    return DirectX::XMVectorReplicate(value);
}

[[nodiscard]] inline auto XM_CALLCONV add(DirectX::FXMVECTOR a, DirectX::FXMVECTOR b) noexcept -> vec
{
    return DirectX::XMVectorAdd(a, b);
}

[[nodiscard]] inline auto XM_CALLCONV subtract(DirectX::FXMVECTOR a, DirectX::FXMVECTOR b) noexcept -> vec
{
    return DirectX::XMVectorSubtract(a, b);
}

[[nodiscard]] inline auto XM_CALLCONV scale(DirectX::FXMVECTOR v, const f32 value) noexcept -> vec
{
    return DirectX::XMVectorScale(v, value);
}

[[nodiscard]] inline auto XM_CALLCONV get_x(DirectX::FXMVECTOR v) noexcept -> f32
{
    return DirectX::XMVectorGetX(v);
}

// The functions with a 3 work on x, y and z. Those with a scalar result return it in every component: read it
// with get_x() or store() to an f32.
[[nodiscard]] inline auto XM_CALLCONV dot3(DirectX::FXMVECTOR a, DirectX::FXMVECTOR b) noexcept -> vec
{
    return DirectX::XMVector3Dot(a, b);
}

[[nodiscard]] inline auto XM_CALLCONV cross3(DirectX::FXMVECTOR a, DirectX::FXMVECTOR b) noexcept -> vec
{
    return DirectX::XMVector3Cross(a, b);
}

[[nodiscard]] inline auto XM_CALLCONV normalize3(DirectX::FXMVECTOR v) noexcept -> vec
{
    return DirectX::XMVector3Normalize(v);
}

[[nodiscard]] inline auto XM_CALLCONV length_sq3(DirectX::FXMVECTOR v) noexcept -> vec
{
    return DirectX::XMVector3LengthSq(v);
}

// A faster, less exact length.
[[nodiscard]] inline auto XM_CALLCONV length_est3(DirectX::FXMVECTOR v) noexcept -> vec
{
    return DirectX::XMVector3LengthEst(v);
}

[[nodiscard]] inline auto XM_CALLCONV reciprocal_length3(DirectX::FXMVECTOR v) noexcept -> vec
{
    return DirectX::XMVector3ReciprocalLength(v);
}

// Rotates v by a unit quaternion; the result's w is 0. The same rotation as XMVector3Rotate (two quaternion
// products), with a cross-product form.
[[nodiscard]] inline auto XM_CALLCONV rotate3(DirectX::FXMVECTOR v, DirectX::FXMVECTOR quaternion) noexcept -> vec
{
    const vec p{DirectX::XMVectorSelect(DirectX::XMVectorZero(), v, DirectX::g_XMSelect1110)};
    const vec c{DirectX::XMVector3Cross(quaternion, p)};
    const vec t{DirectX::XMVectorAdd(c, c)};
    return DirectX::XMVectorAdd(
        DirectX::XMVectorMultiplyAdd(DirectX::XMVectorSplatW(quaternion), t, p),
        DirectX::XMVector3Cross(quaternion, t));
}

// Transforms the point v (w = 1) by m. The result's w is not divided out.
[[nodiscard]] inline auto XM_CALLCONV transform3(DirectX::FXMVECTOR v, DirectX::FXMMATRIX m) noexcept -> vec
{
    return DirectX::XMVector3Transform(v, m);
}

// True when all four components of a and b differ by at most the matching component of 'tolerance'.
[[nodiscard]] inline auto XM_CALLCONV
near_equal4(DirectX::FXMVECTOR a, DirectX::FXMVECTOR b, DirectX::FXMVECTOR tolerance) noexcept -> bool
{
    return DirectX::XMVector4NearEqual(a, b, tolerance);
}

// ---- quaternions --------------------------------------------------------------------------------------------

[[nodiscard]] inline auto XM_CALLCONV quat_identity() noexcept -> vec
{
    return DirectX::XMQuaternionIdentity();
}

// From Euler angles in radians: x is pitch, y is yaw, z is roll. Roll is applied first, then pitch, then yaw.
[[nodiscard]] inline auto XM_CALLCONV quat_from_euler(DirectX::FXMVECTOR angles) noexcept -> vec
{
    return DirectX::XMQuaternionRotationRollPitchYawFromVector(angles);
}

// 'normal_axis' must have length 1.
[[nodiscard]] inline auto XM_CALLCONV quat_from_axis_angle(DirectX::FXMVECTOR normal_axis, const f32 angle) noexcept
    -> vec
{
    return DirectX::XMQuaternionRotationNormal(normal_axis, angle);
}

// The rotation a followed by the rotation b.
[[nodiscard]] inline auto XM_CALLCONV quat_mul(DirectX::FXMVECTOR a, DirectX::FXMVECTOR b) noexcept -> vec
{
    return DirectX::XMQuaternionMultiply(a, b);
}

// The rotation back: quat_mul(q, quat_inverse(q)) is the identity.
[[nodiscard]] inline auto XM_CALLCONV quat_inverse(DirectX::FXMVECTOR q) noexcept -> vec
{
    return DirectX::XMQuaternionInverse(q);
}

// A unit quaternion for the same rotation, or its negation; 'q' must not be zero.
[[nodiscard]] inline auto XM_CALLCONV quat_normalize(DirectX::FXMVECTOR q) noexcept -> vec
{
    return DirectX::XMQuaternionNormalize(q);
}

// The rotation of a matrix without scale (its upper 3x3 part; rows are where +X, +Y and +Z go).
[[nodiscard]] inline auto XM_CALLCONV quat_from_rotation_matrix(DirectX::FXMMATRIX m) noexcept -> vec
{
    return DirectX::XMQuaternionRotationMatrix(m);
}

// ---- matrices -----------------------------------------------------------------------------------------------

[[nodiscard]] inline auto XM_CALLCONV mat_identity() noexcept -> mat
{
    return DirectX::XMMatrixIdentity();
}

// The transform a followed by the transform b.
[[nodiscard]] inline auto XM_CALLCONV mul(DirectX::FXMMATRIX a, DirectX::CXMMATRIX b) noexcept -> mat
{
    return DirectX::XMMatrixMultiply(a, b);
}

[[nodiscard]] inline auto XM_CALLCONV inverse(DirectX::FXMMATRIX m) noexcept -> mat
{
    return DirectX::XMMatrixInverse(nullptr, m);
}

// Splits an affine matrix into its scale, rotation (a quaternion) and translation.
[[nodiscard]] inline auto XM_CALLCONV
decompose(DirectX::FXMMATRIX m, vec &scale, vec &rotation, vec &translation) noexcept -> bool
{
    return DirectX::XMMatrixDecompose(&scale, &rotation, &translation, m);
}

inline auto XM_CALLCONV set_row(mat &m, const u32 row, DirectX::FXMVECTOR v) noexcept -> void
{
    m.r[row] = v;
}

// Scale, then rotate around 'rotation_origin', then translate.
[[nodiscard]] inline auto XM_CALLCONV affine_transform(
    DirectX::FXMVECTOR scale,
    DirectX::FXMVECTOR rotation_origin,
    DirectX::FXMVECTOR rotation_quaternion,
    DirectX::GXMVECTOR translation) noexcept -> mat
{
    return DirectX::XMMatrixAffineTransformation(scale, rotation_origin, rotation_quaternion, translation);
}

// Right-handed view matrix.
[[nodiscard]] inline auto XM_CALLCONV
look_to_rh(DirectX::FXMVECTOR eye_position, DirectX::FXMVECTOR eye_direction, DirectX::FXMVECTOR up_direction) noexcept
    -> mat
{
    return DirectX::XMMatrixLookToRH(eye_position, eye_direction, up_direction);
}

// Right-handed projections to a depth range of [0, 1]. The engine uses reversed Z.
[[nodiscard]] inline auto XM_CALLCONV
perspective_fov_rh(const f32 fov_y, const f32 aspect_ratio, const f32 near_z, const f32 far_z) noexcept -> mat
{
    return DirectX::XMMatrixPerspectiveFovRH(fov_y, aspect_ratio, near_z, far_z);
}

[[nodiscard]] inline auto XM_CALLCONV
orthographic_rh(const f32 view_width, const f32 view_height, const f32 near_z, const f32 far_z) noexcept -> mat
{
    return DirectX::XMMatrixOrthographicRH(view_width, view_height, near_z, far_z);
}

// ---- culling ------------------------------------------------------------------------------------------------

struct Frustum
{
    vec x[2];
    vec y[2];
    vec z[2];
    vec w[2];
};

[[nodiscard]] inline auto make_frustum(const v4 (&planes)[6]) noexcept -> Frustum
{
    constexpr f32 inside{1e30f};
    const v4 &a{planes[0]};
    const v4 &b{planes[1]};
    const v4 &c{planes[2]};
    const v4 &d{planes[3]};
    const v4 &e{planes[4]};
    const v4 &f{planes[5]};
    return Frustum{
        .x = {DirectX::XMVectorSet(a.x, b.x, c.x, d.x), DirectX::XMVectorSet(e.x, f.x, 0.f, 0.f)},
        .y = {DirectX::XMVectorSet(a.y, b.y, c.y, d.y), DirectX::XMVectorSet(e.y, f.y, 0.f, 0.f)},
        .z = {DirectX::XMVectorSet(a.z, b.z, c.z, d.z), DirectX::XMVectorSet(e.z, f.z, 0.f, 0.f)},
        .w = {DirectX::XMVectorSet(a.w, b.w, c.w, d.w), DirectX::XMVectorSet(e.w, f.w, inside, inside)},
    };
}

[[nodiscard]] inline auto intersects(const Frustum &frustum, const v4 &sphere) noexcept -> bool
{
    const vec x{DirectX::XMVectorReplicate(sphere.x)};
    const vec y{DirectX::XMVectorReplicate(sphere.y)};
    const vec z{DirectX::XMVectorReplicate(sphere.z)};
    const vec minus_radius{DirectX::XMVectorReplicate(-sphere.w)};
    vec distance[2];
    for (u32 i{0}; i < 2; ++i)
    {
        distance[i] = DirectX::XMVectorMultiplyAdd(frustum.x[i], x, frustum.w[i]);
        distance[i] = DirectX::XMVectorMultiplyAdd(frustum.y[i], y, distance[i]);
        distance[i] = DirectX::XMVectorMultiplyAdd(frustum.z[i], z, distance[i]);
    }
    return DirectX::XMVector4GreaterOrEqual(distance[0], minus_radius) &&
           DirectX::XMVector4GreaterOrEqual(distance[1], minus_radius);
}

// Fast polynomial approximations (not the <cmath> functions). Angles are in radians.
[[nodiscard]] inline auto sin(f32 angle) noexcept -> f32
{
    return DirectX::XMScalarSin(angle);
}

[[nodiscard]] inline auto cos(f32 angle) noexcept -> f32
{
    return DirectX::XMScalarCos(angle);
}

[[nodiscard]] inline auto acos(f32 value) noexcept -> f32
{
    return DirectX::XMScalarACos(value);
}

[[nodiscard]] inline auto near_equal(const f32 a, const f32 b, const f32 tolerance) noexcept -> bool
{
    return DirectX::XMScalarNearEqual(a, b, tolerance);
}

// IEEE half floats (RGBA16F pixels).
[[nodiscard]] inline auto half_to_float(const u16 value) noexcept -> f32
{
    return DirectX::PackedVector::XMConvertHalfToFloat(value);
}

[[nodiscard]] inline auto float_to_half(const f32 value) noexcept -> u16
{
    return DirectX::PackedVector::XMConvertFloatToHalf(value);
}

}

#ifndef _XM_NO_XMVECTOR_OVERLOADS_
namespace primal
{

using namespace math::vec_operators;

}
#endif
