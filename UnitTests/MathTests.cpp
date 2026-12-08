// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <doctest.h>

#include <cmath>
#include <type_traits>

using namespace primal;

TEST_SUITE_BEGIN("math");

namespace
{

auto is_near(f32 value, f32 expected, f32 tolerance = 1e-5f) -> bool
{
    return std::abs(value - expected) < tolerance;
}

}

static_assert(sizeof(math::v2) == sizeof(f32) * 2);
static_assert(alignof(math::v2) == alignof(f32));
static_assert(sizeof(math::v3) == sizeof(f32) * 3);
static_assert(alignof(math::v3) == alignof(f32));
static_assert(sizeof(math::v4) == sizeof(f32) * 4);
static_assert(alignof(math::v4) == alignof(f32));
static_assert(sizeof(math::v2a) == 16);
static_assert(alignof(math::v2a) == 16);
static_assert(sizeof(math::v3a) == 16);
static_assert(alignof(math::v3a) == 16);
static_assert(sizeof(math::v4a) == 16);
static_assert(alignof(math::v4a) == 16);
static_assert(sizeof(math::m3x3) == sizeof(f32) * 9);
static_assert(sizeof(math::m4x4) == sizeof(f32) * 16);
static_assert(alignof(math::m4x4) == alignof(f32));
static_assert(sizeof(math::m4x4a) == sizeof(f32) * 16);
static_assert(alignof(math::m4x4a) == 16);
static_assert(std::is_trivially_copyable_v<math::v2>);
static_assert(std::is_trivially_copyable_v<math::v3>);
static_assert(std::is_trivially_copyable_v<math::v4>);
static_assert(std::is_trivially_copyable_v<math::m3x3>);
static_assert(std::is_trivially_copyable_v<math::m4x4>);

TEST_CASE("quaternion from Euler angles preserves the DirectXMath convention")
{
    const math::v3 euler{math::half_pi, math::half_pi, 0.f};
    math::v4 quaternion{};
    quaternion = math::quat_from_euler(euler);

    CHECK(is_near(quaternion.x, 0.5f));
    CHECK(is_near(quaternion.y, 0.5f));
    CHECK(is_near(quaternion.z, -0.5f));
    CHECK(is_near(quaternion.w, 0.5f));
}

TEST_CASE("quaternion multiplication preserves identity")
{
    const math::v4 quaternion{math::quat_from_euler({.x = 0.3f, .y = -0.7f, .z = 1.2f})};
    const math::v4 identity{.x = 0.f, .y = 0.f, .z = 0.f, .w = 1.f};
    const math::v4 result{math::quat_multiply(quaternion, identity)};

    CHECK(is_near(result.x, quaternion.x));
    CHECK(is_near(result.y, quaternion.y));
    CHECK(is_near(result.z, quaternion.z));
    CHECK(is_near(result.w, quaternion.w));
}

TEST_CASE("storage API rotates vectors by a quaternion")
{
    const math::v3 rotated{math::rotate(
        math::v3{.x = 1.f, .y = 0.f, .z = 0.f},
        math::quat_from_euler(math::v3{.x = 0.f, .y = 0.f, .z = math::half_pi}))};

    CHECK(is_near(rotated.x, 0.f));
    CHECK(is_near(rotated.y, 1.f));
    CHECK(is_near(rotated.z, 0.f));
}

TEST_CASE("matrix multiplication uses row vectors and scales the translation row")
{
    math::m4x4 translation{};
    translation._11 = 1.f;
    translation._22 = 1.f;
    translation._33 = 1.f;
    translation._41 = 3.f;
    translation._42 = -2.f;
    translation._43 = 5.f;
    translation._44 = 1.f;

    math::m4x4 scale{};
    scale._11 = 2.f;
    scale._22 = 3.f;
    scale._33 = 4.f;
    scale._44 = 1.f;

    math::m4x4 product{};
    math::store(product, math::mul(math::load(translation), math::load(scale)));

    CHECK(is_near(product._11, 2.f));
    CHECK(is_near(product._22, 3.f));
    CHECK(is_near(product._33, 4.f));
    CHECK(is_near(product._41, 6.f));
    CHECK(is_near(product._42, -6.f));
    CHECK(is_near(product._43, 20.f));
    CHECK(is_near(product._44, 1.f));
}

TEST_CASE("matrix inverse returns the inverse of a translated nonuniform scale")
{
    math::m4x4 transform{};
    transform._11 = 2.f;
    transform._22 = 3.f;
    transform._33 = 4.f;
    transform._41 = 6.f;
    transform._42 = -6.f;
    transform._43 = 20.f;
    transform._44 = 1.f;

    math::m4x4 inverse{};
    math::store(inverse, math::inverse(math::load(transform)));

    CHECK(is_near(inverse._11, 0.5f));
    CHECK(is_near(inverse._22, 1.f / 3.f));
    CHECK(is_near(inverse._33, 0.25f));
    CHECK(is_near(inverse._41, -3.f));
    CHECK(is_near(inverse._42, 2.f));
    CHECK(is_near(inverse._43, -5.f));
    CHECK(is_near(inverse._44, 1.f));

    math::m4x4 identity{};
    math::store(identity, math::mul(math::load(transform), math::load(inverse)));
    CHECK(is_near(identity._11, 1.f));
    CHECK(is_near(identity._22, 1.f));
    CHECK(is_near(identity._33, 1.f));
    CHECK(is_near(identity._44, 1.f));
    CHECK(is_near(identity._41, 0.f));
    CHECK(is_near(identity._42, 0.f));
    CHECK(is_near(identity._43, 0.f));
}
