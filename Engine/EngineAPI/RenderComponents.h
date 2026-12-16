// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../Utilities/MathTypes.h"
#include "Reflection.h"

#include <array>

#include "RenderComponents.generated.h"

namespace primal::render
{

inline constexpr u32 max_mesh_materials{16};

PRIMAL_COMPONENT(.name = "render::MeshRenderer")
struct MeshRenderer
{
    PRIMAL_GENERATED_BODY()
    PRIMAL_PROPERTY(.tooltip = "The geometry's content id")
    id::id_type geometry{id::invalid_id};
    PRIMAL_PROPERTY(.tooltip = "Material content ids, one per submesh")
    std::array<id::id_type, max_mesh_materials> materials{};
    u32 material_count{0};
    bool visible{true};
};

PRIMAL_COMPONENT(.name = "render::DirectionalLight")
struct DirectionalLight
{
    PRIMAL_GENERATED_BODY()
    math::v3 color{.x = 1.f, .y = 1.f, .z = 1.f};
    f32 intensity{1.f};
    u64 light_set{0};
    bool enabled{true};
};

PRIMAL_COMPONENT(.name = "render::PointLight")
struct PointLight
{
    PRIMAL_GENERATED_BODY()
    math::v3 color{.x = 1.f, .y = 1.f, .z = 1.f};
    f32 intensity{1.f};
    math::v3 attenuation{.x = 1.f, .y = 1.f, .z = 1.f};
    f32 range{1.f};
    u64 light_set{0};
    bool enabled{true};
};

PRIMAL_COMPONENT(.name = "render::SpotLight")
struct SpotLight
{
    PRIMAL_GENERATED_BODY()
    math::v3 color{.x = 1.f, .y = 1.f, .z = 1.f};
    f32 intensity{1.f};
    math::v3 attenuation{.x = 1.f, .y = 1.f, .z = 1.f};
    f32 range{1.f};
    PRIMAL_PROPERTY(.min = 0.f, .max = 3.14f, .tooltip = "The inner cone's angle in radians")
    f32 umbra{0.1f * math::pi};
    PRIMAL_PROPERTY(.min = 0.f, .max = 3.14f, .tooltip = "The outer cone's angle in radians, at least the umbra")
    f32 penumbra{0.2f * math::pi};
    u64 light_set{0};
    bool enabled{true};
};

PRIMAL_COMPONENT(.name = "render::AmbientLight")
struct AmbientLight
{
    PRIMAL_GENERATED_BODY()
    math::v3 color{.x = 1.f, .y = 1.f, .z = 1.f};
    f32 intensity{1.f};
    id::id_type diffuse_texture{id::invalid_id};
    id::id_type specular_texture{id::invalid_id};
    id::id_type brdf_lut_texture{id::invalid_id};
    u64 light_set{0};
    bool enabled{true};
};

PRIMAL_ENUM(.name = "render::Projection")
enum class Projection : u32
{
    perspective,
    orthographic,
};

PRIMAL_COMPONENT(.name = "render::Camera")
struct Camera
{
    PRIMAL_GENERATED_BODY()
    Projection projection{Projection::perspective};
    math::v3 up{.x = 0.f, .y = 1.f, .z = 0.f};
    PRIMAL_PROPERTY(.min = 0.01f, .max = 0.99f, .tooltip = "Vertical field of view as a fraction of pi")
    f32 field_of_view{0.25f};
    f32 aspect_ratio{16.f / 10.f};
    f32 view_width{1920.f};
    f32 view_height{1080.f};
    f32 near_z{0.1f};
    f32 far_z{100.f};
};

}
