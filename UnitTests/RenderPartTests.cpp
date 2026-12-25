// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/CommonDefinitions.h"
#include "Components/Entity.h"
#include "Core/Log.h"
#include "ECS/Ecs.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"

#include <doctest.h>

#include <array>
#include <ostream>
#include <span>
#include <vector>

import primal.frame;

using namespace primal;

TEST_SUITE_BEGIN("render parts");

namespace
{

// Actors are global: a test starts and ends without any.
class Scene
{
  public:
    Scene()
    {
        actor::destroy_all();
        _actor = actor::spawn({.name = "Scene"}).get();
        REQUIRE(_actor != nullptr);
    }
    ~Scene()
    {
        actor::destroy_all();
        log::flush();
        log::enable_console(true);
    }
    DISABLE_COPY_AND_MOVE(Scene);

  protected:
    actor::Actor *_actor{nullptr};
};

class Shield : public actor::MeshPart
{
    PRIMAL_ACTOR_CLASS(Shield, actor::MeshPart)
  public:
    using MeshPart::MeshPart;
};

template <class C>
auto count_with() -> u32
{
    u32 count{0};
    game_entity::world().each<const C>([&count](ecs::entity_id, const C &) { ++count; });
    return count;
}

// Whether a call marks the part's component as changed. The renderer and later the editor rely on that.
template <class C, class Function>
auto marks(const actor::Part &part, const Function &change) -> bool
{
    ecs::World &world{game_entity::world()};
    const ecs::entity_id entity{part.entity().get_id()};
    world.advance_version();
    const u32 before{world.component_version<C>(entity)};
    change();
    return world.component_version<C>(entity) != before;
}

}

TEST_CASE_FIXTURE(Scene, "each part adds its component with the values it is given")
{
    constexpr std::array<id::id_type, 2> materials{11, 12};
    const actor::MeshPart *const mesh{
        _actor->add_part<actor::MeshPart>("Mesh", {}, nullptr, id::id_type{7}, materials)};
    const actor::DirectionalLightPart *const sun{
        _actor->add_part<actor::DirectionalLightPart>("Sun", {}, nullptr, render::DirectionalLight{.intensity = 2.f})};
    const actor::PointLightPart *const lamp{
        _actor->add_part<actor::PointLightPart>("Lamp", {}, nullptr, render::PointLight{.range = 3.f, .light_set = 1})};
    const actor::SpotLightPart *const spot{
        _actor->add_part<actor::SpotLightPart>("Spot", {}, nullptr, render::SpotLight{.umbra = 0.25f})};
    const actor::AmbientLightPart *const sky{
        _actor->add_part<actor::AmbientLightPart>("Sky", {}, nullptr, render::AmbientLight{.diffuse_texture = 4})};
    const actor::CameraPart *const camera{_actor->add_part<actor::CameraPart>(
        "Camera", {}, nullptr, render::Camera{.projection = render::Projection::orthographic})};
    REQUIRE(mesh != nullptr);
    REQUIRE(sun != nullptr);
    REQUIRE(lamp != nullptr);
    REQUIRE(spot != nullptr);
    REQUIRE(sky != nullptr);
    REQUIRE(camera != nullptr);

    const render::MeshRenderer *const renderer{mesh->get<render::MeshRenderer>()};
    REQUIRE(renderer != nullptr);
    CHECK(renderer->geometry == 7);
    CHECK(renderer->material_count == 2);
    CHECK(renderer->materials[0] == 11);
    CHECK(renderer->materials[1] == 12);
    CHECK(renderer->materials[2] == id::invalid_id);
    CHECK(renderer->visible);
    CHECK(&mesh->mesh() == renderer); // the component itself, not a copy
    CHECK(mesh->materials().size() == 2);

    CHECK(sun->light().intensity == 2.f);
    CHECK(sun->has<render::DirectionalLight>());
    CHECK_FALSE(sun->has<render::PointLight>());
    CHECK(lamp->light().range == 3.f);
    CHECK(lamp->light().light_set == 1);
    CHECK(spot->light().umbra == 0.25f);
    CHECK(sky->light().diffuse_texture == 4);
    CHECK_FALSE(id::is_valid(sky->light().specular_texture));
    CHECK(camera->camera().projection == render::Projection::orthographic);

    CHECK(_actor->part<actor::MeshPart>("Mesh") == mesh);
    CHECK(_actor->part("Lamp") == lamp);
    CHECK(_actor->parts_of<actor::PointLightPart>().size() == 1);
}

TEST_CASE_FIXTURE(Scene, "a mesh part's setters write its component and mark the change")
{
    const actor::MeshPart *const mesh{_actor->add_part<actor::MeshPart>("Mesh")};
    REQUIRE(mesh != nullptr);
    CHECK(mesh->materials().empty());
    CHECK_FALSE(id::is_valid(mesh->geometry()));

    const std::vector<id::id_type> materials{1, 2, 3};
    CHECK(marks<render::MeshRenderer>(*mesh, [&] { mesh->set_mesh(5, materials); }));
    CHECK(marks<render::MeshRenderer>(*mesh, [&] { mesh->set_material(1, 9); }));
    CHECK(marks<render::MeshRenderer>(*mesh, [&] { mesh->set_visible(false); }));
    CHECK(mesh->geometry() == 5);
    CHECK(mesh->materials().size() == 3);
    CHECK(mesh->materials()[1] == 9);
    CHECK_FALSE(mesh->is_visible());

    // Fewer materials than before leave none of the old ones.
    mesh->set_mesh(6, std::span{materials}.first(1));
    CHECK(mesh->mesh().material_count == 1);
    CHECK(mesh->mesh().materials[1] == id::invalid_id);

    CHECK_FALSE(marks<render::MeshRenderer>(*mesh, [&] { static_cast<void>(mesh->materials()); }));
}

TEST_CASE_FIXTURE(Scene, "a mesh part refuses materials it has no place for")
{
    log::enable_console(false); // the errors are expected
    const std::vector<id::id_type> materials{1, 2};
    const actor::MeshPart *const mesh{_actor->add_part<actor::MeshPart>(
        "Mesh", {}, nullptr, id::id_type{5}, std::span<const id::id_type>{materials})};
    REQUIRE(mesh != nullptr);
    const render::MeshRenderer before{mesh->mesh()};

    CHECK_FALSE(marks<render::MeshRenderer>(*mesh, [&] { mesh->set_material(2, 9); }));
    CHECK_FALSE(marks<render::MeshRenderer>(*mesh, [&] { mesh->set_material(1000, 9); }));
    CHECK(mesh->mesh().materials == before.materials);

    std::vector<id::id_type> many(render::max_mesh_materials, id::id_type{3});
    mesh->set_mesh(6, many);
    CHECK(mesh->materials().size() == render::max_mesh_materials);
    many.push_back(4);
    CHECK_FALSE(marks<render::MeshRenderer>(*mesh, [&] { mesh->set_mesh(7, many); }));
    CHECK(mesh->geometry() == 6);
}

TEST_CASE_FIXTURE(Scene, "the light parts' setters write their component and mark the change")
{
    const actor::DirectionalLightPart *const sun{_actor->add_part<actor::DirectionalLightPart>("Sun")};
    const actor::PointLightPart *const lamp{_actor->add_part<actor::PointLightPart>("Lamp")};
    const actor::SpotLightPart *const spot{_actor->add_part<actor::SpotLightPart>("Spot")};
    const actor::AmbientLightPart *const sky{_actor->add_part<actor::AmbientLightPart>("Sky")};
    REQUIRE(sun != nullptr);
    REQUIRE(lamp != nullptr);
    REQUIRE(spot != nullptr);
    REQUIRE(sky != nullptr);

    using render::SpotLight;
    CHECK(marks<SpotLight>(*spot, [&] { spot->set_color({.x = 0.5f, .y = 0.25f, .z = 1.f}); }));
    CHECK(marks<SpotLight>(*spot, [&] { spot->set_intensity(4.f); }));
    CHECK(marks<SpotLight>(*spot, [&] { spot->set_enabled(false); }));
    CHECK(marks<SpotLight>(*spot, [&] { spot->set_light_set(3); }));
    CHECK(marks<SpotLight>(*spot, [&] { spot->set_range(8.f); }));
    CHECK(marks<SpotLight>(*spot, [&] { spot->set_attenuation({.x = 1.f, .y = 2.f, .z = 3.f}); }));
    CHECK(marks<SpotLight>(*spot, [&] { spot->set_cone_angles(0.2f, 0.4f); }));
    const SpotLight &light{spot->light()};
    CHECK(light.color.y == 0.25f);
    CHECK(light.intensity == 4.f);
    CHECK_FALSE(light.enabled);
    CHECK(light.light_set == 3);
    CHECK(light.range == 8.f);
    CHECK(light.attenuation.z == 3.f);
    CHECK(light.umbra == 0.2f);
    CHECK(light.penumbra == 0.4f);

    CHECK(marks<render::PointLight>(*lamp, [&] { lamp->set_range(6.f); }));
    CHECK(marks<render::PointLight>(*lamp, [&] { lamp->set_attenuation({.x = 4.f, .y = 5.f, .z = 6.f}); }));
    CHECK(lamp->light().range == 6.f);
    CHECK(lamp->light().attenuation.x == 4.f);

    CHECK(marks<render::DirectionalLight>(*sun, [&] { sun->set_light({.intensity = 7.f, .light_set = 2}); }));
    CHECK(sun->light().intensity == 7.f);
    CHECK(sun->light().light_set == 2);

    CHECK(marks<render::AmbientLight>(*sky, [&] { sky->set_textures(1, 2, 3); }));
    CHECK(sky->light().diffuse_texture == 1);
    CHECK(sky->light().specular_texture == 2);
    CHECK(sky->light().brdf_lut_texture == 3);
}

TEST_CASE_FIXTURE(Scene, "a camera part's setters write its component and mark the change")
{
    const actor::CameraPart *const camera{_actor->add_part<actor::CameraPart>("Camera")};
    REQUIRE(camera != nullptr);
    using render::Camera;
    CHECK(marks<Camera>(*camera, [&] { camera->set_projection(render::Projection::orthographic); }));
    CHECK(marks<Camera>(*camera, [&] { camera->set_up({.x = 1.f}); }));
    CHECK(marks<Camera>(*camera, [&] { camera->set_field_of_view(0.4f); }));
    CHECK(marks<Camera>(*camera, [&] { camera->set_aspect_ratio(2.f); }));
    CHECK(marks<Camera>(*camera, [&] { camera->set_view_size(20.f, 12.f); }));
    CHECK(marks<Camera>(*camera, [&] { camera->set_range(0.5f, 50.f); }));
    const Camera &now{camera->camera()};
    CHECK(now.projection == render::Projection::orthographic);
    CHECK(now.up.x == 1.f);
    CHECK(now.field_of_view == 0.4f);
    CHECK(now.aspect_ratio == 2.f);
    CHECK(now.view_width == 20.f);
    CHECK(now.view_height == 12.f);
    CHECK(now.near_z == 0.5f);
    CHECK(now.far_z == 50.f);

    CHECK(marks<Camera>(*camera, [&] { camera->set_camera({}); }));
    CHECK(camera->camera().projection == render::Projection::perspective);
}

TEST_CASE_FIXTURE(Scene, "a game's class derived from a mesh part is found as either")
{
    constexpr std::array<id::id_type, 1> materials{2};
    const Shield *const shield{_actor->add_part<Shield>("Shield", {}, nullptr, id::id_type{3}, materials)};
    REQUIRE(shield != nullptr);
    CHECK(shield->geometry() == 3);
    CHECK(_actor->part<actor::MeshPart>("Shield") == shield);
    CHECK(_actor->part<Shield>("Shield") == shield);
    CHECK(actor::PartRef<actor::MeshPart>{shield}.get() == shield);
    CHECK(shield->class_name() == "Shield");
}

TEST_CASE_FIXTURE(Scene, "a part added inside a frame has its component from the next sync point on")
{
    const u32 before{count_with<render::PointLight>()};
    frame::run(1.f / 60.f, [this] { _actor->queue_add_part<actor::PointLightPart>("Lamp"); });
    CHECK(_actor->parts_of<actor::PointLightPart>().empty());
    CHECK(count_with<render::PointLight>() == before);
    frame::run(1.f / 60.f, [] {});
    CHECK(_actor->parts_of<actor::PointLightPart>().size() == 1);
    CHECK(count_with<render::PointLight>() == before + 1);
}

TEST_CASE_FIXTURE(Scene, "a component goes with its part, and with its actor")
{
    const u32 meshes{count_with<render::MeshRenderer>()};
    const u32 cameras{count_with<render::Camera>()};
    _actor->add_part<actor::MeshPart>("First");
    actor::MeshPart *const second{_actor->add_part<actor::MeshPart>("Second")};
    REQUIRE(second != nullptr);
    _actor->add_part<actor::CameraPart>("Camera", {}, second);
    CHECK(count_with<render::MeshRenderer>() == meshes + 2);
    CHECK(count_with<render::Camera>() == cameras + 1);

    _actor->remove_part(*second);
    CHECK(count_with<render::MeshRenderer>() == meshes + 1);
    CHECK(count_with<render::Camera>() == cameras);

    _actor->destroy();
    CHECK(count_with<render::MeshRenderer>() == meshes);
}

#if defined(NDEBUG)
TEST_CASE_FIXTURE(Scene, "a part whose component was removed reads the defaults and writes nothing")
{
    log::enable_console(false); // the errors are expected
    const actor::PointLightPart *const lamp{
        _actor->add_part<actor::PointLightPart>("Lamp", {}, nullptr, render::PointLight{.range = 9.f})};
    REQUIRE(lamp != nullptr);
    game_entity::world().remove<render::PointLight>(lamp->entity().get_id());
    CHECK(lamp->light().range == render::PointLight{}.range);
    lamp->set_range(5.f);
    CHECK(lamp->light().range == render::PointLight{}.range);
    CHECK_FALSE(lamp->has<render::PointLight>());
}
#endif

TEST_SUITE_END();
