// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../ECS/Ecs.h"
#include "../Utilities/MathTypes.h"
#include "Actor.h"
#include "GameEntity.h"
#include "RenderComponents.h"

#include <algorithm>
#include <cassert>
#include <span>

// The parts that show something: a mesh, the four kinds of light and a camera. Each one adds its component
// (RenderComponents.h) to its entity when it is made, and that is the only copy of the data. The renderer reads the
// components, so a change shows in the next frame. Games can derive their own classes from these.
//
//     actor::PointLightPart *const lamp{lantern->add_part<actor::PointLightPart>(
//         "Lamp", {.position = {.y = 2.f}}, nullptr, render::PointLight{.intensity = 3.f})};
//     lamp->set_range(5.f);
namespace primal::actor
{

namespace detail
{

// A part whose entity has a C from the start.
template <class C>
class ComponentPart : public Part
{
  public:
    ComponentPart(const PartInit &init, const C &value)
        : Part{init}
    {
        game_entity::world().add(init.entity, value);
    }

  protected:
    [[nodiscard]] auto data() const -> const C &
    {
        if (const C *const value{this->template get<C>()})
        {
            return *value;
        }
        report_missing();
        static const C defaults{};
        return defaults;
    }

    // Calls change(C &) and marks the component as changed.
    template <class Function>
    auto edit(const Function &change) const -> void
    {
        if (C *const value{this->template write<C>()})
        {
            change(*value);
            return;
        }
        report_missing();
    }

  private:
    // Game code took the component off the entity. Reads give the defaults then, and writes do nothing.
    auto report_missing() const -> void
    {
        this->owner().log_error("the part {} has lost its component", this->name());
        assert(false && "The component of a part was removed from its entity.");
    }
};

// What every kind of light has.
template <class C>
class LightPart : public ComponentPart<C>
{
  public:
    using ComponentPart<C>::ComponentPart;

    [[nodiscard]] auto light() const -> const C &
    {
        return this->data();
    }
    auto set_light(const C &value) const -> void
    {
        this->edit([&](C &light) { light = value; });
    }
    auto set_color(const math::v3 color) const -> void
    {
        this->edit([&](C &light) { light.color = color; });
    }
    auto set_intensity(const f32 intensity) const -> void
    {
        this->edit([&](C &light) { light.intensity = intensity; });
    }
    auto set_enabled(const bool enabled) const -> void
    {
        this->edit([&](C &light) { light.enabled = enabled; });
    }
    // A surface is lit by one light set, the one its frame names.
    auto set_light_set(const u64 light_set) const -> void
    {
        this->edit([&](C &light) { light.light_set = light_set; });
    }
};

}

// Draws a geometry, with one material for each of its submeshes.
class MeshPart : public detail::ComponentPart<render::MeshRenderer>
{
    PRIMAL_ACTOR_CLASS(MeshPart, detail::ComponentPart<render::MeshRenderer>)
  public:
    // Draws nothing until set_mesh().
    explicit MeshPart(const PartInit &init)
        : ComponentPart{init, {}}
    {
    }
    MeshPart(const PartInit &init, const id::id_type geometry, const std::span<const id::id_type> materials)
        : ComponentPart{init, {}}
    {
        set_mesh(geometry, materials);
    }

    [[nodiscard]] auto mesh() const -> const render::MeshRenderer &
    {
        return data();
    }
    [[nodiscard]] auto geometry() const -> id::id_type
    {
        return data().geometry;
    }
    [[nodiscard]] auto materials() const -> std::span<const id::id_type>
    {
        const render::MeshRenderer &mesh{data()};
        return {mesh.materials.data(), mesh.material_count};
    }
    [[nodiscard]] auto is_visible() const -> bool
    {
        return data().visible;
    }

    // Content ids. Nothing changes, and it is logged, with more than render::max_mesh_materials.
    auto set_mesh(const id::id_type geometry, const std::span<const id::id_type> materials) const -> void
    {
        if (materials.size() > render::max_mesh_materials)
        {
            owner().log_error(
                "the part {} can't have {} materials: {} is the most",
                name(),
                materials.size(),
                render::max_mesh_materials);
            return;
        }
        edit(
            [&](render::MeshRenderer &mesh)
            {
                mesh.geometry = geometry;
                mesh.materials.fill(id::invalid_id);
                std::ranges::copy(materials, mesh.materials.begin());
                mesh.material_count = static_cast<u32>(materials.size());
            });
    }
    // Nothing changes, and it is logged, when the mesh has no such submesh.
    auto set_material(const u32 submesh, const id::id_type material) const -> void
    {
        if (submesh >= materials().size())
        {
            owner().log_error(
                "the part {} has no submesh {}: it has materials for {}", name(), submesh, materials().size());
            return;
        }
        edit([&](render::MeshRenderer &mesh) { mesh.materials[submesh] = material; });
    }
    auto set_visible(const bool visible) const -> void
    {
        edit([&](render::MeshRenderer &mesh) { mesh.visible = visible; });
    }
};

// Shines along its front, from everywhere.
class DirectionalLightPart : public detail::LightPart<render::DirectionalLight>
{
    PRIMAL_ACTOR_CLASS(DirectionalLightPart, detail::LightPart<render::DirectionalLight>)
  public:
    explicit DirectionalLightPart(const PartInit &init, const render::DirectionalLight &light = {})
        : LightPart{init, light}
    {
    }
};

class PointLightPart : public detail::LightPart<render::PointLight>
{
    PRIMAL_ACTOR_CLASS(PointLightPart, detail::LightPart<render::PointLight>)
  public:
    explicit PointLightPart(const PartInit &init, const render::PointLight &light = {})
        : LightPart{init, light}
    {
    }

    auto set_range(const f32 range) const -> void
    {
        edit([&](render::PointLight &light) { light.range = range; });
    }
    auto set_attenuation(const math::v3 attenuation) const -> void
    {
        edit([&](render::PointLight &light) { light.attenuation = attenuation; });
    }
};

// Shines along its front.
class SpotLightPart : public detail::LightPart<render::SpotLight>
{
    PRIMAL_ACTOR_CLASS(SpotLightPart, detail::LightPart<render::SpotLight>)
  public:
    explicit SpotLightPart(const PartInit &init, const render::SpotLight &light = {})
        : LightPart{init, light}
    {
    }

    auto set_range(const f32 range) const -> void
    {
        edit([&](render::SpotLight &light) { light.range = range; });
    }
    auto set_attenuation(const math::v3 attenuation) const -> void
    {
        edit([&](render::SpotLight &light) { light.attenuation = attenuation; });
    }
    // The full angles of the inner and the outer cone in radians, less than pi, the outer at least the inner.
    auto set_cone_angles(const f32 umbra, const f32 penumbra) const -> void
    {
        edit(
            [&](render::SpotLight &light)
            {
                light.umbra = umbra;
                light.penumbra = penumbra;
            });
    }
};

// Light from all around, from the pictures of an environment.
class AmbientLightPart : public detail::LightPart<render::AmbientLight>
{
    PRIMAL_ACTOR_CLASS(AmbientLightPart, detail::LightPart<render::AmbientLight>)
  public:
    explicit AmbientLightPart(const PartInit &init, const render::AmbientLight &light = {})
        : LightPart{init, light}
    {
    }

    // Content ids: two cube maps and the BRDF lookup table.
    auto set_textures(const id::id_type diffuse, const id::id_type specular, const id::id_type brdf_lut) const -> void
    {
        edit(
            [&](render::AmbientLight &light)
            {
                light.diffuse_texture = diffuse;
                light.specular_texture = specular;
                light.brdf_lut_texture = brdf_lut;
            });
    }
};

// Looks along its front.
class CameraPart : public detail::ComponentPart<render::Camera>
{
    PRIMAL_ACTOR_CLASS(CameraPart, detail::ComponentPart<render::Camera>)
  public:
    explicit CameraPart(const PartInit &init, const render::Camera &camera = {})
        : ComponentPart{init, camera}
    {
    }

    [[nodiscard]] auto camera() const -> const render::Camera &
    {
        return data();
    }
    auto set_camera(const render::Camera &value) const -> void
    {
        edit([&](render::Camera &camera) { camera = value; });
    }
    auto set_projection(const render::Projection projection) const -> void
    {
        edit([&](render::Camera &camera) { camera.projection = projection; });
    }
    auto set_up(const math::v3 up) const -> void
    {
        edit([&](render::Camera &camera) { camera.up = up; });
    }
    // Perspective: the vertical angle as a fraction of pi.
    auto set_field_of_view(const f32 field_of_view) const -> void
    {
        edit([&](render::Camera &camera) { camera.field_of_view = field_of_view; });
    }
    // Perspective: width / height.
    auto set_aspect_ratio(const f32 aspect_ratio) const -> void
    {
        edit([&](render::Camera &camera) { camera.aspect_ratio = aspect_ratio; });
    }
    // Orthographic: how much of the world is in view.
    auto set_view_size(const f32 width, const f32 height) const -> void
    {
        edit(
            [&](render::Camera &camera)
            {
                camera.view_width = width;
                camera.view_height = height;
            });
    }
    // The nearest and the farthest distance that is drawn.
    auto set_range(const f32 near_z, const f32 far_z) const -> void
    {
        edit(
            [&](render::Camera &camera)
            {
                camera.near_z = near_z;
                camera.far_z = far_z;
            });
    }
};

}
