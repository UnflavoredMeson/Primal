// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "WorldTransforms.h"

#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace primal::editor::model
{

auto rotation_of(const Transform &transform) -> math::v4
{
    return math::quat_from_euler(math::to_radians(transform.rotation_degrees));
}

auto euler_degrees_of(const math::v4 &rotation) -> math::v3
{
    // The elements of the rotation's matrix that are products of the angles' sines and cosines.
    const auto [x, y, z, w]{rotation};
    const f32 sin_pitch{2.f * (x * w - y * z)};
    constexpr f32 almost_vertical{0.999999f};
    if (std::abs(sin_pitch) > almost_vertical)
    {
        const f32 yaw{std::atan2(2.f * (y * w - x * z), 1.f - (2.f * (y * y + z * z)))};
        return math::to_degrees({.x = std::copysign(std::numbers::pi_v<f32> / 2.f, sin_pitch), .y = yaw, .z = 0.f});
    }
    return math::to_degrees(
        {.x = std::asin(sin_pitch),
         .y = std::atan2(2.f * (x * z + y * w), 1.f - (2.f * (x * x + y * y))),
         .z = std::atan2(2.f * (x * y + z * w), 1.f - (2.f * (x * x + z * z)))});
}

auto world_matrix(const Scene &scene, const Guid &part) -> math::m4x4
{
    math::mat world{math::mat_identity()};
    const Actor *actor{owner_of(scene, part)};
    Guid at{part};
    while (actor != nullptr)
    {
        const Part &current{*std::ranges::find(actor->parts, at, &Part::guid)};
        const Transform &transform{current.transform};
        world = math::mul(
            world,
            math::affine_transform(
                math::load(transform.scale),
                math::quat_identity(),
                math::load(rotation_of(transform)),
                math::load(transform.position)));
        at = current.parent;
        if (!at.is_valid())
        {
            at = actor->attached_to;
            actor = at.is_valid() ? owner_of(scene, at) : nullptr;
        }
    }
    math::m4x4 result{};
    math::store(result, world);
    return result;
}

auto local_transform(const math::m4x4 &world, const math::m4x4 &parent) -> std::optional<Transform>
{
    math::vec scale{};
    math::vec rotation{};
    math::vec translation{};
    if (!math::decompose(math::mul(math::load(world), math::inverse(math::load(parent))), scale, rotation, translation))
    {
        return std::nullopt;
    }
    const Transform local{
        .position = math::to_v3(translation),
        .rotation_degrees = euler_degrees_of(math::to_v4(rotation)),
        .scale = math::to_v3(scale)};
    return is_finite(local) ? std::optional{local} : std::nullopt;
}

auto is_finite(const Transform &transform) -> bool
{
    const auto is_finite_v3{[](const math::v3 &v)
                            { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }};
    return is_finite_v3(transform.position) && is_finite_v3(transform.rotation_degrees) &&
           is_finite_v3(transform.scale);
}

}
