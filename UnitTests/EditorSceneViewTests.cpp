// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Transform.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "Model/EditorCamera.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/GizmoDrag.h"
#include "Model/NewActor.h"
#include "Model/PartComponents.h"
#include "Model/PrefabEdits.h"
#include "Model/PrefabInstances.h"
#include "Model/SceneMarkers.h"
#include "Model/SceneView.h"
#include "Model/ViewMath.h"
#include "Model/ViewportPicking.h"
#include "Model/WorldTransforms.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace primal;
using namespace primal::editor;

namespace
{

constexpr id::id_type gray{22};
// What the renderer would have of the project's meshes.
constexpr model::Guid hull{.high = 1, .low = 2};
const model::shown_meshes meshes{{hull, {.geometry = id::id_type{11}, .submesh_count = 2}}};

struct Scene
{
    Scene()
    {
        state.project = model::Project{
            .name = "Ship",
            .file = "Ship.primal",
            .scenes = {{.path = "Scenes/Main.scene", .scene = {.name = "Main"}}}};
    }

    auto add(const std::string_view part_class, const model::Transform &transform = {}) -> model::Guid
    {
        model::Actor actor{model::make_actor_of_part(part_class)};
        actor.parts.front().transform = transform;
        const model::Guid root{actor.parts.front().guid};
        REQUIRE(model::add_actor(state, std::move(actor)).has_value());
        return root;
    }

    [[nodiscard]] auto scene() const -> const model::Scene &
    {
        const model::Scene *const active{model::active_scene(state)};
        REQUIRE(active != nullptr);
        return *active;
    }

    [[nodiscard]] auto actor_of(const model::Guid &part) const -> const model::Actor &
    {
        const model::Actor *const actor{model::owner_of(scene(), part)};
        REQUIRE(actor != nullptr);
        return *actor;
    }

    [[nodiscard]] auto transform_of(const model::Guid &part) const -> model::Transform
    {
        const model::Actor &actor{actor_of(part)};
        return std::ranges::find(actor.parts, part, &model::Part::guid)->transform;
    }

    model::EditorState state{};
};

auto mesh_owner(const model::Guid &part) -> model::FieldOwner
{
    return {.object = part, .behavior = {}, .component = "render::MeshRenderer"};
}

auto check_near(const math::v3 &a, const math::v3 &b, const f32 tolerance = 1e-3f) -> void
{
    CHECK(std::abs(a.x - b.x) <= tolerance);
    CHECK(std::abs(a.y - b.y) <= tolerance);
    CHECK(std::abs(a.z - b.z) <= tolerance);
}

auto check_near(const math::m4x4 &a, const math::m4x4 &b, const f32 tolerance = 1e-3f) -> void
{
    using values = std::array<f32, 16>;
    const auto left{std::bit_cast<values>(a)};
    const auto right{std::bit_cast<values>(b)};
    for (size_t i{0}; i < left.size(); ++i)
    {
        CHECK(std::abs(left[i] - right[i]) <= tolerance);
    }
}

auto moved_by(math::m4x4 matrix, const math::v3 &delta) -> math::m4x4
{
    matrix._41 += delta.x;
    matrix._42 += delta.y;
    matrix._43 += delta.z;
    return matrix;
}

// Turned in place about an axis of the world.
auto turned_by(const math::m4x4 &matrix, const math::v3 &euler_radians) -> math::m4x4
{
    math::m4x4 result{};
    math::store(
        result,
        math::mul(
            math::load(matrix),
            math::affine_transform(
                math::load(math::v3{.x = 1.f, .y = 1.f, .z = 1.f}),
                math::quat_identity(),
                math::load(math::quat_from_euler(euler_radians)),
                math::load(math::v3{}))));
    result._41 = matrix._41;
    result._42 = matrix._42;
    result._43 = matrix._43;
    return result;
}

}

TEST_SUITE_BEGIN("editor_scene_view");

TEST_CASE("part components: the class's values with the scene's over them")
{
    Scene s{};
    const model::Guid lamp{s.add("actor::PointLightPart")};
    REQUIRE(
        model::set_field(s.state, {.object = lamp, .behavior = {}, .component = "render::PointLight"}, "range", "4.5")
            .has_value());
    const auto light{model::component_of<render::PointLight>(s.actor_of(lamp), s.actor_of(lamp).parts[0])};
    REQUIRE(light.has_value());
    CHECK(light.value_or(render::PointLight{}).range == 4.5f);
    CHECK(light.value_or(render::PointLight{.intensity = -1.f}).intensity == render::PointLight{}.intensity);
    CHECK_FALSE(model::component_of<render::SpotLight>(s.actor_of(lamp), s.actor_of(lamp).parts[0]).has_value());

    // The actor's constructor gives its lamp another intensity than the light's class does.
    const model::Actor crane{model::make_actor("EditTestCrane")};
    const auto part{std::ranges::find(crane.parts, "Lamp", &model::Part::name)};
    REQUIRE(part != crane.parts.end());
    const auto made{model::component_of<render::PointLight>(crane, *part)};
    CHECK(made.value_or(render::PointLight{}).intensity == 7.f);
}

TEST_CASE("scene view: entities follow parents, edits and undo, and go away")
{
    Scene s{};
    const u32 count_before{game_entity::world().entity_count()};
    const model::Guid base{s.add(
        "actor::MeshPart",
        {.position = {.x = 1.f, .y = 2.f, .z = 3.f},
         .rotation_degrees = {.x = 0.f, .y = 90.f, .z = 0.f},
         .scale = {.x = 1.f, .y = 1.f, .z = 3.f}})};
    // Turned under a parent with an uneven scale: only a real hierarchy gets its shear right.
    const model::Guid child{s.add(
        "actor::PointLightPart",
        {.position = {.x = 0.f, .y = 0.f, .z = 2.f}, .rotation_degrees = {.x = 0.f, .y = 45.f, .z = 0.f}})};
    // Added after its parent, then moved in front of it: the order in the list doesn't matter.
    REQUIRE(model::attach_actor(s.state, s.actor_of(base).guid, {}).has_value());
    REQUIRE(model::attach_actor(s.state, s.actor_of(child).guid, base).has_value());

    model::SceneView view{};
    const auto check_matrices{[&]
                              {
                                  view.update(&s.scene(), meshes, gray);
                                  transform::update_matrices();
                                  for (const model::Guid &part : {base, child})
                                  {
                                      math::m4x4 world{};
                                      math::m4x4 inverse{};
                                      transform::get_transform_matrices(view.entity_of(part).get_id(), world, inverse);
                                      check_near(world, model::world_matrix(s.scene(), part));
                                  }
                              }};
    check_matrices();
    CHECK(view.entity_count() == 2);
    const render::MeshRenderer *const mesh{view.entity_of(base).get<render::MeshRenderer>()};
    REQUIRE(mesh != nullptr);
    CHECK_FALSE(id::is_valid(mesh->geometry));
    CHECK(mesh->material_count == 0);
    CHECK(mesh->visible);

    // A moved part, a changed light and another mesh keep their entities.
    const game_entity::EntityId entity{view.entity_of(base).get_id()};
    REQUIRE(model::set_assets(s.state, std::vector{mesh_owner(base)}, "geometry", hull).has_value());
    check_matrices();
    const auto shown{[&] { return *view.entity_of(base).get<render::MeshRenderer>(); }};
    CHECK(shown().geometry == id::id_type{11});
    CHECK(shown().material_count == 2);
    CHECK(shown().materials[0] == gray);
    CHECK(shown().materials[1] == gray);
    CHECK(shown().materials[2] != gray);
    // The scene is the same, and its mesh was imported again.
    view.update(&s.scene(), {{hull, {.geometry = id::id_type{12}, .submesh_count = 1}}}, gray);
    CHECK(shown().geometry == id::id_type{12});
    CHECK(shown().material_count == 1);
    view.update(&s.scene(), meshes, id::invalid_id); // the renderer didn't take the material
    CHECK_FALSE(id::is_valid(shown().geometry));
    REQUIRE(model::undo(s.state));
    check_matrices();
    CHECK_FALSE(id::is_valid(shown().geometry));
    model::Transform transform{s.transform_of(base)};
    transform.position.x = -4.f;
    REQUIRE(model::set_transform(s.state, base, transform).has_value());
    REQUIRE(
        model::set_field(
            s.state, {.object = child, .behavior = {}, .component = "render::PointLight"}, "intensity", "9.0")
            .has_value());
    check_matrices();
    CHECK(view.entity_of(base).get_id() == entity);
    REQUIRE(view.entity_of(child).get<render::PointLight>() != nullptr);
    CHECK(view.entity_of(child).get<render::PointLight>()->intensity == 9.f);
    REQUIRE(model::undo(s.state));
    REQUIRE(model::undo(s.state));
    check_matrices();
    CHECK(view.entity_of(child).get<render::PointLight>()->intensity == render::PointLight{}.intensity);

    // What hangs on something disabled is off too.
    REQUIRE(model::set_part_enabled(s.state, base, false).has_value());
    check_matrices();
    CHECK_FALSE(view.entity_of(base).has<render::MeshRenderer>());
    CHECK_FALSE(view.entity_of(child).has<render::PointLight>());

    // The scene's data is never touched.
    CHECK(s.actor_of(base).parts[0].components.empty());

    view.update(nullptr, meshes, gray);
    CHECK(view.entity_count() == 0);
    CHECK(game_entity::world().entity_count() == count_before);
}

TEST_CASE("gizmo: moves in the world under a turned and scaled parent, as one step")
{
    Scene s{};
    const model::Guid base{s.add(
        "actor::Part",
        {.position = {.x = 5.f, .y = 0.f, .z = 0.f},
         .rotation_degrees = {.x = 0.f, .y = 90.f, .z = 0.f},
         .scale = {.x = 2.f, .y = 2.f, .z = 2.f}})};
    const model::Guid child{s.add("actor::MeshPart", {.position = {.x = 0.3f, .y = 0.f, .z = 0.2f}})};
    REQUIRE(model::attach_actor(s.state, s.actor_of(child).guid, base).has_value());
    s.state.selection = model::select_actor(s.actor_of(child).guid);
    const model::Transform start{s.transform_of(child)};
    const math::m4x4 matrix{model::gizmo_matrix(s.scene(), child)};
    const u64 version_before{s.state.history.version()};

    model::begin_gizmo_drag(s.state);
    model::update_gizmo_drag(s.state, moved_by(matrix, {.x = 0.5f}), false);
    model::update_gizmo_drag(s.state, moved_by(matrix, {.x = 1.7f}), false);
    const math::m4x4 world{model::world_matrix(s.scene(), child)};
    check_near(
        {.x = world._41, .y = world._42, .z = world._43}, {.x = matrix._41 + 1.7f, .y = matrix._42, .z = matrix._43});
    // To the world's grid, only along the axis that moved.
    model::update_gizmo_drag(s.state, moved_by(matrix, {.x = 1.7f}), true);
    const math::m4x4 snapped{model::world_matrix(s.scene(), child)};
    CHECK(std::abs(std::remainder(snapped._41, model::move_step)) < 1e-3f);
    CHECK(snapped._43 == doctest::Approx(matrix._43));
    CHECK(std::abs(std::remainder(matrix._43, model::move_step)) > 1e-2f);
    model::end_gizmo_drag(s.state);

    REQUIRE(model::undo(s.state));
    CHECK(s.transform_of(child) == start);
    CHECK(s.state.history.version() == version_before);

    // Back where it began: no step at all.
    model::begin_gizmo_drag(s.state);
    model::update_gizmo_drag(s.state, moved_by(matrix, {.y = 3.f}), false);
    model::update_gizmo_drag(s.state, matrix, false);
    model::end_gizmo_drag(s.state);
    CHECK(s.transform_of(child) == start);
    CHECK(s.state.history.version() == version_before);
}

TEST_CASE("gizmo: turns about the world's axes, past 90 degrees and in steps")
{
    Scene s{};
    const model::Guid part{s.add(
        "actor::MeshPart",
        {.rotation_degrees = {.x = 0.f, .y = 80.f, .z = 0.f}, .scale = {.x = -1.f, .y = 2.f, .z = 1.f}})};
    s.state.selection = model::select_part(s.actor_of(part).guid, part);
    s.state.gizmo.operation = model::GizmoOperation::rotate;
    const math::m4x4 matrix{model::gizmo_matrix(s.scene(), part)};
    model::begin_gizmo_drag(s.state);
    for (const f32 degrees : {10.f, 20.f, 60.f, 110.f, 150.f, 200.f})
    {
        model::update_gizmo_drag(s.state, turned_by(matrix, {.y = degrees * math::to_rad}), false);
        check_near(s.transform_of(part).rotation_degrees, {.x = 0.f, .y = 80.f + degrees, .z = 0.f}, 0.05f);
    }
    model::update_gizmo_drag(s.state, turned_by(matrix, {.y = 26.f * math::to_rad}), true);
    check_near(s.transform_of(part).rotation_degrees, {.x = 0.f, .y = 110.f, .z = 0.f}, 0.05f);
    // A mirrored object stays mirrored, and only the turn changes.
    check_near(s.transform_of(part).scale, {.x = -1.f, .y = 2.f, .z = 1.f}, 0.f);
    model::update_gizmo_drag(s.state, turned_by(matrix, {.x = 0.4f, .z = 0.3f}), false);
    check_near(model::gizmo_matrix(s.scene(), part), turned_by(matrix, {.x = 0.4f, .z = 0.3f}));
    model::end_gizmo_drag(s.state);
}

TEST_CASE("gizmo: scales along its own axes and never to 0")
{
    Scene s{};
    const model::Guid part{s.add("actor::MeshPart", {.scale = {.x = 2.f, .y = -1.f, .z = 0.7f}})};
    s.state.selection = model::select_actor(s.actor_of(part).guid);
    s.state.gizmo.operation = model::GizmoOperation::scale;
    math::m4x4 matrix{model::gizmo_matrix(s.scene(), part)};
    model::begin_gizmo_drag(s.state);
    matrix._11 *= 1.26f;
    model::update_gizmo_drag(s.state, matrix, false);
    check_near(s.transform_of(part).scale, {.x = 2.52f, .y = -1.f, .z = 0.7f});
    model::update_gizmo_drag(s.state, matrix, true);
    check_near(s.transform_of(part).scale, {.x = 2.5f, .y = -1.f, .z = 0.7f});
    matrix._22 *= 0.001f;
    model::update_gizmo_drag(s.state, matrix, true);
    check_near(s.transform_of(part).scale, {.x = 2.5f, .y = -model::scale_step, .z = 0.7f});
    model::end_gizmo_drag(s.state);
}

// Three actors: `child` hangs on `base`, `other` is free. The main one, with the gizmo, is the last in `selected`.
struct Several : Scene
{
    model::Guid base{add("actor::Part", {.position = {.x = 5.f}, .scale = {.x = 2.f, .y = 2.f, .z = 2.f}})};
    model::Guid child{add("actor::MeshPart", {.position = {.x = 6.f, .y = 1.f}})};
    model::Guid other{
        add("actor::MeshPart",
            {.position = {.x = 1.f, .y = 0.f, .z = 4.f}, .rotation_degrees = {.x = 20.f, .y = 30.f, .z = 0.f}})};

    Several()
    {
        REQUIRE(model::attach_actor(state, actor_of(child).guid, base).has_value());
    }
    auto select(const std::vector<model::Guid> &parts) -> void
    {
        std::vector<model::Guid> actors;
        actors.reserve(parts.size());
        for (const model::Guid &part : parts)
        {
            actors.push_back(actor_of(part).guid);
        }
        state.selection = model::select_actors(actors);
    }
    [[nodiscard]] auto place(const model::Guid &part) const -> math::v3
    {
        const math::m4x4 world{model::world_matrix(scene(), part)};
        return {.x = world._41, .y = world._42, .z = world._43};
    }
};

TEST_CASE("gizmo: moves all that is selected by the same way, in one step")
{
    Several s{};
    for (const bool is_child_main : {false, true})
    {
        CAPTURE(is_child_main);
        s.select(is_child_main ? std::vector{s.other, s.base, s.child} : std::vector{s.child, s.base, s.other});
        const model::Guid main{is_child_main ? s.child : s.other};
        REQUIRE(model::gizmo_target(s.state) == main);
        const math::m4x4 matrix{model::gizmo_matrix(s.scene(), main)};
        const std::array before{s.transform_of(s.base), s.transform_of(s.child), s.transform_of(s.other)};
        const std::array places{s.place(s.base), s.place(s.child), s.place(s.other)};
        const u64 version_before{s.state.history.version()};
        model::begin_gizmo_drag(s.state);
        model::update_gizmo_drag(s.state, moved_by(matrix, {.y = 0.6f}), false);
        model::update_gizmo_drag(s.state, moved_by(matrix, {.x = 1.2f}), false);
        check_near(s.place(s.base), {.x = places[0].x + 1.2f, .y = places[0].y, .z = places[0].z});
        // Once, with what it hangs on.
        check_near(s.place(s.child), {.x = places[1].x + 1.2f, .y = places[1].y, .z = places[1].z});
        CHECK(s.transform_of(s.child) == before[1]);
        check_near(s.place(s.other), {.x = places[2].x + 1.2f, .y = places[2].y, .z = places[2].z});
        // The main one goes to the grid, and the others keep their distance to it.
        model::update_gizmo_drag(s.state, moved_by(matrix, {.x = 1.2f}), true);
        CHECK(std::abs(std::remainder(s.place(main).x, model::move_step)) < 1e-3f);
        const math::v3 base{s.place(s.base)};
        const math::v3 other{s.place(s.other)};
        CHECK(other.x - base.x == doctest::Approx(places[2].x - places[0].x));
        model::end_gizmo_drag(s.state);
        REQUIRE(model::undo(s.state));
        CHECK(std::array{s.transform_of(s.base), s.transform_of(s.child), s.transform_of(s.other)} == before);
        CHECK(s.state.history.version() == version_before);
        CHECK(model::selected_actors(s.state.selection).size() == 3);
    }
}

TEST_CASE("gizmo: turns all that is selected as one object around the main one")
{
    Several s{};
    s.select({s.child, s.base, s.other});
    s.state.gizmo.operation = model::GizmoOperation::rotate;
    const math::m4x4 matrix{model::gizmo_matrix(s.scene(), s.other)};
    const math::m4x4 base{model::gizmo_matrix(s.scene(), s.base)};
    const math::m4x4 child{model::world_matrix(s.scene(), s.child)};
    const model::Transform other{s.transform_of(s.other)};
    model::begin_gizmo_drag(s.state);
    model::update_gizmo_drag(s.state, turned_by(matrix, {.y = 91.f * math::to_rad}), true);
    // A quarter turn about the world's y axis takes x to -z and z to x.
    const auto turned{
        [&](const math::v3 &place) -> math::v3
        {
            return {
                .x = other.position.x + (place.z - other.position.z),
                .y = place.y,
                .z = other.position.z - (place.x - other.position.x)};
        }};
    check_near(s.place(s.base), turned({.x = base._41, .y = base._42, .z = base._43}));
    check_near(s.place(s.child), turned({.x = child._41, .y = child._42, .z = child._43}));
    check_near(s.transform_of(s.other).position, other.position, 0.f);
    check_near(model::gizmo_matrix(s.scene(), s.other), turned_by(matrix, {.y = 90.f * math::to_rad}));
    check_near(s.transform_of(s.base).rotation_degrees, {.x = 0.f, .y = 90.f, .z = 0.f}, 0.05f);
    check_near(s.transform_of(s.base).scale, {.x = 2.f, .y = 2.f, .z = 2.f}, 0.f);
    model::end_gizmo_drag(s.state);
}

TEST_CASE("gizmo: scales each selected one in its place")
{
    Several s{};
    s.select({s.child, s.base, s.other});
    s.state.gizmo.operation = model::GizmoOperation::scale;
    math::m4x4 matrix{model::gizmo_matrix(s.scene(), s.other)};
    const math::v3 base{s.place(s.base)};
    const math::v3 other{s.place(s.other)};
    for (f32 *const value : {&matrix._11, &matrix._12, &matrix._13})
    {
        *value *= 1.5f;
    }
    model::begin_gizmo_drag(s.state);
    model::update_gizmo_drag(s.state, matrix, false);
    check_near(s.transform_of(s.other).scale, {.x = 1.5f, .y = 1.f, .z = 1.f});
    check_near(s.transform_of(s.base).scale, {.x = 3.f, .y = 2.f, .z = 2.f});
    check_near(s.transform_of(s.child).scale, {.x = 0.5f, .y = 0.5f, .z = 0.5f});
    check_near(s.place(s.base), base, 0.f);
    check_near(s.place(s.other), other, 0.f);
    model::end_gizmo_drag(s.state);
}

TEST_CASE("gizmo: a part of the selection that goes during a drag ends it")
{
    Several s{};
    s.select({s.base, s.other});
    const math::m4x4 matrix{model::gizmo_matrix(s.scene(), s.other)};
    model::begin_gizmo_drag(s.state);
    REQUIRE(model::remove_actor(s.state, s.actor_of(s.base).guid).has_value());
    model::update_gizmo_drag(s.state, moved_by(matrix, {.x = 1.f}), false);
    CHECK_FALSE(s.state.gizmo.drag.has_value());
    check_near(s.place(s.other), {.x = 1.f, .y = 0.f, .z = 4.f}, 0.f);
}

TEST_CASE("frame selected: all of the selected actors are in the view")
{
    Several s{};
    model::ViewportState &viewport{s.state.viewport};
    const model::Guid far_away{s.add("actor::MeshPart", {.position = {.x = 41.f, .y = 0.f, .z = 4.f}})};
    s.select({s.other, far_away});
    model::frame_selected(s.state);
    const model::EditorCamera &camera{viewport.views.at(model::active_view(viewport)).camera};
    check_near(camera.focus, {.x = 21.f, .y = 0.f, .z = 4.f}, 0.5f);
    CHECK(camera.distance > 20.f);
}

TEST_CASE("gizmo: survives what goes away under it")
{
    Scene s{};
    const model::Guid part{s.add("actor::MeshPart")};
    CHECK(model::gizmo_target(s.state) == part);
    const math::m4x4 matrix{model::gizmo_matrix(s.scene(), part)};
    model::begin_gizmo_drag(s.state);
    REQUIRE(model::remove_actor(s.state, s.actor_of(part).guid).has_value());
    model::update_gizmo_drag(s.state, moved_by(matrix, {.x = 1.f}), false);
    CHECK_FALSE(s.state.gizmo.drag.has_value());
    CHECK_FALSE(model::gizmo_target(s.state).has_value());
    model::begin_gizmo_drag(s.state);
    CHECK_FALSE(s.state.gizmo.drag.has_value());

    // A parent with a scale of 0: there is no way back into it.
    const model::Guid flat{s.add("actor::Part", {.scale = {.x = 0.f, .y = 1.f, .z = 1.f}})};
    const model::Guid child{s.add("actor::MeshPart")};
    REQUIRE(model::attach_actor(s.state, s.actor_of(child).guid, flat).has_value());
    s.state.selection = model::select_actor(s.actor_of(child).guid);
    model::begin_gizmo_drag(s.state);
    model::update_gizmo_drag(s.state, moved_by(model::gizmo_matrix(s.scene(), child), {.x = 1.f}), false);
    model::end_gizmo_drag(s.state);
    CHECK(model::is_finite(s.transform_of(child)));

    // It doesn't hold back what is selected with it.
    const model::Guid free{s.add("actor::MeshPart")};
    s.state.selection = model::select_actors(std::vector{s.actor_of(child).guid, s.actor_of(free).guid});
    model::begin_gizmo_drag(s.state);
    model::update_gizmo_drag(s.state, moved_by(model::gizmo_matrix(s.scene(), free), {.x = 1.f}), false);
    model::end_gizmo_drag(s.state);
    CHECK(s.transform_of(free).position.x == doctest::Approx(1.f));
    CHECK(model::is_finite(s.transform_of(child)));
}

TEST_CASE("markers: lights and cameras have lines, and the selected one shows its reach")
{
    Scene s{};
    s.add("actor::MeshPart");
    model::EditorCamera camera{.orientation = {.x = 0.f, .y = 0.f, .z = 0.f, .w = 1.f}, .distance = 10.f};
    // A mesh is the renderer's, and without one there is a box.
    const model::Guid box{s.scene().actors.front().parts.front().guid};
    CHECK(model::scene_markers(s.scene(), {}, camera, {}).size() == 12);
    REQUIRE(model::set_assets(s.state, std::vector{mesh_owner(box)}, "geometry", hull).has_value());
    CHECK(model::scene_markers(s.scene(), {}, camera, {}).size() == 12);
    CHECK(model::scene_markers(s.scene(), {}, camera, meshes).empty());
    const model::Guid lamp{s.add("actor::PointLightPart", {.scale = {.x = 9.f, .y = 9.f, .z = 9.f}})};
    REQUIRE(
        model::set_field(s.state, {.object = lamp, .behavior = {}, .component = "render::PointLight"}, "range", "6.0")
            .has_value());
    const auto reach{[&](const model::Selection &selection)
                     {
                         f32 farthest{0.f};
                         for (const auto &[part, a, b, is_selected] :
                              model::scene_markers(s.scene(), selection, camera, meshes))
                         {
                             farthest = std::max(farthest, std::hypot(a.x, a.y, a.z));
                         }
                         return farthest;
                     }};
    CHECK(reach({}) == doctest::Approx(0.3f));
    CHECK(reach(model::select_actor(s.actor_of(lamp).guid)) == doctest::Approx(6.f));
    const model::Guid first{s.actor_of(lamp).guid};
    const model::Guid second{s.scene().actors.front().guid};
    CHECK(reach(model::select_actors(std::vector{first, second})) == doctest::Approx(6.f));
    // An orthographic view has no distance: the symbols go by how much it shows.
    model::EditorCamera top{};
    top.set_kind(model::ViewKind::top, 1.f);
    top.view_width = 10.f;
    std::swap(camera, top);
    const f32 near_reach{reach({})};
    CHECK(near_reach == doctest::Approx(0.2f));
    camera.view_width = 20.f;
    camera.focus.y = 400.f;
    CHECK(reach({}) == doctest::Approx(2.f * near_reach));
    for (const std::string_view part_class :
         {"actor::DirectionalLightPart", "actor::SpotLightPart", "actor::AmbientLightPart", "actor::CameraPart"})
    {
        const size_t count_before{model::scene_markers(s.scene(), {}, camera, meshes).size()};
        const model::Guid part{s.add(part_class)};
        CHECK(model::scene_markers(s.scene(), {}, camera, meshes).size() > count_before);
        const auto selected{
            model::scene_markers(s.scene(), model::select_actor(s.actor_of(part).guid), camera, meshes)};
        CHECK(std::ranges::any_of(selected, &model::MarkerLine::is_selected));
    }
}

TEST_CASE("markers: a part without a mesh is a box with the part's transform, while it would show")
{
    Scene s{};
    const model::Guid part{s.add(
        "actor::MeshPart", {.position = {.x = 3.f, .y = 1.f, .z = 0.f}, .scale = {.x = 2.f, .y = 1.f, .z = 4.f}})};
    const model::EditorCamera camera{};
    const auto lines{[&](const model::Selection &selection)
                     { return model::scene_markers(s.scene(), selection, camera, {}); }};
    math::v3 low{.x = 100.f, .y = 100.f, .z = 100.f};
    math::v3 high{.x = -100.f, .y = -100.f, .z = -100.f};
    for (const model::MarkerLine &line : lines({}))
    {
        CHECK(line.part == part);
        CHECK_FALSE(line.is_selected);
        // Along one axis only: an edge, not a diagonal.
        CHECK((line.a.x != line.b.x) + (line.a.y != line.b.y) + (line.a.z != line.b.z) == 1);
        for (const math::v3 &end : {line.a, line.b})
        {
            low = {.x = std::min(low.x, end.x), .y = std::min(low.y, end.y), .z = std::min(low.z, end.z)};
            high = {.x = std::max(high.x, end.x), .y = std::max(high.y, end.y), .z = std::max(high.z, end.z)};
        }
    }
    check_near(low, {.x = 2.f, .y = 0.5f, .z = -2.f});
    check_near(high, {.x = 4.f, .y = 1.5f, .z = 2.f});
    CHECK(std::ranges::all_of(lines(model::select_actor(s.actor_of(part).guid)), &model::MarkerLine::is_selected));

    REQUIRE(model::set_field(s.state, mesh_owner(part), "visible", "false").has_value());
    CHECK(lines({}).empty());
    REQUIRE(model::undo(s.state));
    REQUIRE(model::set_actor_enabled(s.state, s.actor_of(part).guid, false).has_value());
    CHECK(lines({}).empty());
}

TEST_CASE("picking: lights and cameras are found by their lines, a few pixels beside them too")
{
    Scene s{};
    const model::Guid with_mesh{s.add("actor::MeshPart")};
    REQUIRE(model::set_assets(s.state, std::vector{mesh_owner(with_mesh)}, "geometry", hull).has_value());
    const model::Guid lamp{s.add("actor::PointLightPart", {.position = {.x = 2.f, .y = 0.f, .z = 0.f}})};
    const model::Guid eye{s.add("actor::CameraPart", {.position = {.x = -2.f, .y = 1.f, .z = 0.f}})};
    constexpr math::v2 size{.x = 800.f, .y = 600.f};
    for (const model::ViewKind kind : {model::ViewKind::perspective, model::ViewKind::front})
    {
        CAPTURE(model::view_kind_name(kind));
        model::EditorCamera camera{.orientation = {.x = 0.f, .y = 0.f, .z = 0.f, .w = 1.f}, .distance = 10.f};
        camera.set_kind(kind, size.x / size.y);
        const auto pixel_of{
            [&](const math::v3 &point)
            {
                return model::project_point(camera.view_projection(size.x / size.y), point, size).value_or(math::v2{});
            }};
        const auto at{
            [&](const math::v2 pixel, const f32 beside)
            { return model::marker_at(s.scene(), camera, meshes, {.x = pixel.x, .y = pixel.y + beside}, size); }};
        const math::v2 lamp_pixel{pixel_of({.x = 2.f, .y = 0.f, .z = 0.f})};
        CHECK(at(lamp_pixel, 0.f) == lamp);
        CHECK(at(pixel_of({.x = -2.f, .y = 1.f, .z = 0.f}), 0.f) == eye);
        CHECK_FALSE(at(pixel_of({}), 0.f).has_value()); // a mesh is the renderer's
        // From above: the first line that the point comes near is the circle's top.
        f32 reach{0.f};
        for (u32 above{60}; above > 0 && reach == 0.f; --above)
        {
            reach = at(lamp_pixel, -static_cast<f32>(above)) ? static_cast<f32>(above) : 0.f;
        }
        f32 top{0.f};
        for (const model::MarkerLine &line : model::scene_markers(s.scene(), {}, camera, meshes))
        {
            top = line.part == lamp ? std::max(top, lamp_pixel.y - pixel_of(line.a).y) : top;
        }
        CHECK(top > 5.f);
        CHECK(reach > top + 3.f);
        CHECK(reach < top + 9.f);
    }
    // Of two that are close together the nearer one, whatever their order.
    const model::Guid beside{s.add("actor::PointLightPart", {.position = {.x = 2.97f, .y = 0.f, .z = 0.f}})};
    model::EditorCamera camera{.orientation = {.x = 0.f, .y = 0.f, .z = 0.f, .w = 1.f}, .distance = 10.f};
    camera.set_kind(model::ViewKind::front, size.x / size.y);
    camera.view_width = 20.f; // 40 pixels for a meter, and circles of 0.4 meters
    for (const auto &[part, x] : {std::pair{lamp, 2.45f}, std::pair{beside, 2.52f}})
    {
        const auto pixel{
            model::project_point(camera.view_projection(size.x / size.y), {.x = x, .y = 0.f, .z = 0.f}, size)};
        REQUIRE(pixel.has_value());
        CHECK(model::marker_at(s.scene(), camera, meshes, pixel.value_or(math::v2{}), size) == part);
    }
    // Behind the camera is nothing.
    const model::EditorCamera turned{
        .focus = {.x = 0.f, .y = 0.f, .z = 30.f},
        .orientation = {.x = 0.f, .y = 0.f, .z = 0.f, .w = 1.f},
        .distance = 5.f};
    for (u32 x{0}; x < 800; x += 20)
    {
        CHECK_FALSE(
            model::marker_at(s.scene(), turned, meshes, {.x = static_cast<f32>(x), .y = 300.f}, size).has_value());
    }
}

TEST_CASE("picking: a click selects the actor, one with Ctrl adds it, and one on nothing clears")
{
    Several s{};
    model::SceneView view;
    view.update(&s.scene(), meshes, gray);
    const auto answer{[&](const model::Guid &part, const bool is_toggle = false)
                      { model::answer_pick(s.state, view, {.is_toggle = is_toggle}, view.entity_of(part).get_id()); }};
    const model::Guid child{s.actor_of(s.child).guid};
    const model::Guid other{s.actor_of(s.other).guid};
    s.state.selection = {};
    const u64 version_before{s.state.history.version()};
    answer(s.child);
    CHECK(s.state.selection == model::select_actor(child));
    answer(s.other);
    CHECK(s.state.selection == model::select_actor(other));
    answer(s.child, true);
    CHECK(s.state.selection == model::select_actors(std::vector{other, child}));
    answer(s.child, true);
    CHECK(s.state.selection == model::select_actor(other));
    // One that misses while a selection is collected doesn't throw it away.
    model::answer_pick(s.state, view, {.is_toggle = true}, id::invalid_id);
    CHECK(s.state.selection == model::select_actor(other));
    model::answer_pick(s.state, view, {}, id::invalid_id);
    CHECK(s.state.selection == model::Selection{});
    CHECK(s.state.history.version() == version_before); // not an edit
}

TEST_CASE("picking: an answer for something that is gone changes nothing")
{
    Several s{};
    model::SceneView view;
    view.update(&s.scene(), meshes, gray);
    const id::id_type entity{view.entity_of(s.child).get_id()};
    s.select({s.other});
    const model::Selection before{s.state.selection};
    REQUIRE(model::remove_actors(s.state, std::vector{s.actor_of(s.child).guid}).has_value());
    // The view may not have seen the change yet, or it has.
    model::answer_pick(s.state, view, {}, entity);
    CHECK(s.state.selection == before);
    view.update(&s.scene(), meshes, gray);
    model::answer_pick(s.state, view, {}, entity);
    CHECK(s.state.selection == before);
    model::answer_pick(s.state, view, {.is_toggle = true}, entity);
    CHECK(s.state.selection == before);
}

TEST_CASE("picking: a double click selects the part, but an instance is always whole")
{
    Several s{};
    const model::Guid owner{s.actor_of(s.other).guid};
    const model::Guid part{model::add_part(s.state, owner, s.other, "actor::MeshPart").value_or(model::Guid{})};
    REQUIRE(part.is_valid());
    model::SceneView view;
    const auto answer{
        [&](const bool is_part, const bool is_toggle = false)
        {
            view.update(&s.scene(), meshes, gray);
            model::answer_pick(
                s.state, view, {.is_toggle = is_toggle, .is_part = is_part}, view.entity_of(part).get_id());
        }};
    answer(true);
    CHECK(s.state.selection == model::select_part(owner, part));
    answer(false);
    CHECK(s.state.selection == model::select_actor(owner));
    s.state.selection = {};
    answer(true, true); // only actors are added
    CHECK(s.state.selection == model::select_actor(owner));
    // As the instance of a prefab that isn't there: its parts are its own copies all the same.
    REQUIRE(s.state.project.has_value());
    model::Scene &scene{s.state.project->scenes.at(0).scene}; // NOLINT(bugprone-unchecked-optional-access)
    std::ranges::find(scene.actors, owner, &model::Actor::guid)->prefab = model::new_guid();
    s.state.selection = {};
    answer(true);
    CHECK(s.state.selection == model::select_actor(owner));
}

TEST_CASE("picking: in Edit Prefab a click selects the part")
{
    Several s{};
    const model::Guid owner{s.actor_of(s.other).guid};
    model::SceneView view;
    view.update(&s.scene(), meshes, gray);
    s.state.prefab_session.emplace();
    for (const bool is_toggle : {false, true})
    {
        s.state.selection = {};
        model::answer_pick(s.state, view, {.is_toggle = is_toggle}, view.entity_of(s.other).get_id());
        CHECK(s.state.selection == model::select_part(owner, s.other));
    }
}

TEST_CASE("picking: a light wins over the mesh behind it, and the rest waits for the renderer")
{
    Scene s{};
    const model::Guid lamp{s.add("actor::PointLightPart")};
    s.add("actor::MeshPart", {.position = {.x = 0.f, .y = 0.f, .z = 3.f}});
    s.state.selection = {};
    model::ViewState &view{s.state.viewport.views.at(1)};
    view.wanted_size = {.x = 400, .y = 300};
    model::click_view(s.state, {.view = 1, .position = {.x = 200.f, .y = 150.f}});
    CHECK(s.state.selection == model::select_actor(s.actor_of(lamp).guid));
    CHECK_FALSE(s.state.viewport.pick.has_value());
    model::click_view(s.state, {.view = 1, .position = {.x = 200.f, .y = 150.f}, .is_part = true});
    CHECK(s.state.selection == model::select_part(s.actor_of(lamp).guid, lamp));
    model::click_view(s.state, {.view = 1, .position = {.x = 200.f, .y = 150.f}, .is_toggle = true});
    CHECK(s.state.selection == model::select_actor(s.actor_of(lamp).guid));

    model::click_view(s.state, {.view = 1, .position = {.x = 20.f, .y = 30.f}, .is_toggle = true});
    CHECK(s.state.selection == model::select_actor(s.actor_of(lamp).guid)); // until the answer
    REQUIRE(s.state.viewport.pick.has_value());
    const model::ViewPick pick{s.state.viewport.pick.value_or(model::ViewPick{})};
    CHECK(pick.view == 1);
    CHECK(pick.position.x == 20.f);
    CHECK(pick.position.y == 30.f);
    CHECK(pick.is_toggle);
}

TEST_CASE("picking: the outline goes around the selected actors' parts, not around what hangs on them")
{
    Several s{};
    const model::Guid owner{s.actor_of(s.other).guid};
    const model::Guid part{model::add_part(s.state, owner, s.other, "actor::MeshPart").value_or(model::Guid{})};
    const auto sorted{[](std::vector<model::Guid> parts)
                      {
                          std::ranges::sort(parts);
                          return parts;
                      }};
    const auto parts_of{[&](const model::Selection &selection)
                        { return sorted(model::selected_parts(s.scene(), selection)); }};
    CHECK(parts_of({}).empty());
    CHECK(parts_of(model::select_scene("Scenes/Main.scene")).empty());
    CHECK(parts_of(model::select_actor(s.actor_of(s.base).guid)) == std::vector{s.base});
    CHECK(parts_of(model::select_actor(owner)) == sorted({s.other, part}));
    CHECK(parts_of(model::select_behavior(owner, 0)) == sorted({s.other, part}));
    CHECK(parts_of(model::select_part(owner, part)) == std::vector{part});
    s.select({s.other, s.child});
    CHECK(parts_of(s.state.selection) == sorted({s.other, part, s.child}));

    model::SceneView view;
    view.update(&s.scene(), meshes, gray);
    std::vector<id::id_type> entities{view.entities_of({s.child, model::new_guid(), s.other})};
    std::vector<id::id_type> expected{view.entity_of(s.child).get_id(), view.entity_of(s.other).get_id()};
    std::ranges::sort(entities);
    std::ranges::sort(expected);
    CHECK(entities == expected);
    CHECK(view.part_of(expected[0]).has_value());
    CHECK_FALSE(view.part_of(id::invalid_id).has_value());
}

TEST_SUITE_END();
