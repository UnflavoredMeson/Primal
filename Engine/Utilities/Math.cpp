// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Math.h"

#include "MathSimd.h"

namespace primal::math
{

auto quat_from_euler(const v3 angles) -> v4
{
    return to_v4(quat_from_euler(load(angles)));
}

auto quat_multiply(const v4 first, const v4 second) -> v4
{
    return to_v4(quat_mul(load(first), load(second)));
}

auto rotate(const v3 vector, const v4 quaternion) -> v3
{
    return to_v3(rotate3(load(vector), load(quaternion)));
}

}
