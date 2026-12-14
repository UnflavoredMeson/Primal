// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Geometry.h"

#include <expected>

namespace primal::tools
{
enum class PrimitiveMeshType : u32
{
    plane,
    cube,
    uv_sphere,
    ico_sphere,
    cylinder,
    capsule,

    count
};

struct PrimitiveInitInfo
{
    PrimitiveMeshType type;
    u32 segments[3]{1, 1, 1};
    math::v3 size{.x = 1.f, .y = 1.f, .z = 1.f};
    u32 lod{0};
};

enum class PrimitiveError : u32
{
    not_implemented,
    bad_size,
};

[[nodiscard]] auto create_primitive_mesh(const PrimitiveInitInfo &info) -> std::expected<Scene, PrimitiveError>;

}
