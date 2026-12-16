// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/Camera.h"
#include "Utilities/MathSimd.h"

#include <doctest.h>

#include <array>
#include <bit>
#include <cmath>
#include <optional>

using namespace primal;

TEST_SUITE_BEGIN("graphics camera");

namespace
{

constexpr f32 matrix_tolerance{1e-4f};

auto is_near(const f32 value, const f32 expected, const f32 tolerance = matrix_tolerance) -> bool
{
    return std::abs(value - expected) <= tolerance;
}

auto as_v3(const math::vec &value) -> math::v3
{
    math::v3 result{};
    math::store(result, value);
    return result;
}

auto is_near_v3(const math::v3 &value, const math::v3 &expected, const f32 tolerance = matrix_tolerance) -> bool
{
    return is_near(value.x, expected.x, tolerance) && is_near(value.y, expected.y, tolerance) &&
           is_near(value.z, expected.z, tolerance);
}

auto matrix_values(const math::mat &matrix) -> std::array<f32, 16>
{
    math::m4x4 stored{};
    math::store(stored, matrix);
    return std::bit_cast<std::array<f32, 16>>(stored);
}

auto check_matrix(const math::mat &actual, const math::mat &expected) -> void
{
    const auto actual_values{matrix_values(actual)};
    const auto expected_values{matrix_values(expected)};
    for (u32 i{0}; i < actual_values.size(); ++i)
    {
        CHECK(is_near(actual_values[i], expected_values[i]));
    }
}

struct ScopedEntity
{
    game_entity::Entity value;

    ~ScopedEntity()
    {
        if (value.is_valid() && game_entity::is_alive(value.get_id()))
        {
            game_entity::remove(value.get_id());
        }
    }
};

auto create_entity(transform::InitInfo &transform) -> game_entity::Entity
{
    return game_entity::create(game_entity::EntityInfo{.transform = &transform});
}

}

TEST_CASE("a perspective camera builds the view and reversed-Z projection from its component and transform")
{
    transform::InitInfo transform{
        .position = {3.f, 4.f, 5.f},
        .rotation = {0.f, 0.70710678f, 0.f, 0.70710678f}, // 90 degrees around Y: the entity faces +X
        .scale = {1.f, 1.f, 1.f}};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());

    const render::Camera component{
        .projection = render::Projection::perspective,
        .up = {.x = 0.f, .y = 1.f, .z = 0.f},
        .field_of_view = 0.3f,
        .aspect_ratio = 1.6f,
        .view_width = 1280.f,
        .view_height = 720.f,
        .near_z = 0.1f,
        .far_z = 250.f};
    game_entity::world().add(entity.value.get_id(), component);

    const std::optional<graphics::camera::RenderCamera> found{graphics::camera::camera_of(entity.value.get_id())};
    REQUIRE(found.has_value());
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): the REQUIRE above checks it
    const graphics::camera::RenderCamera &render_camera{found.value()};

    CHECK(render_camera.projection_type() == render::Projection::perspective);
    CHECK(is_near(render_camera.near_z(), component.near_z));
    CHECK(is_near(render_camera.far_z(), component.far_z));
    CHECK(is_near(render_camera.field_of_view(), component.field_of_view));
    CHECK(is_near(render_camera.aspect_ratio(), component.aspect_ratio));
    CHECK(is_near(render_camera.view_width(), component.view_width));
    CHECK(is_near(render_camera.view_height(), component.view_height));

    const math::v3 position{.x = 3.f, .y = 4.f, .z = 5.f};
    const math::v3 direction{.x = 1.f, .y = 0.f, .z = 0.f};
    const math::v3 up{.x = 0.f, .y = 1.f, .z = 0.f};
    CHECK(is_near_v3(as_v3(render_camera.position()), position));
    CHECK(is_near_v3(as_v3(render_camera.direction()), direction));
    CHECK(is_near_v3(as_v3(render_camera.up()), up));

    const math::vec position_vector{math::load(position)};
    const math::vec direction_vector{math::load(direction)};
    const math::vec up_vector{math::load(up)};
    const math::mat expected_view{math::look_to_rh(position_vector, direction_vector, up_vector)};
    const math::mat expected_projection{math::perspective_fov_rh(
        component.field_of_view * math::pi, component.aspect_ratio, component.far_z, component.near_z)};

    check_matrix(render_camera.view(), expected_view);
    check_matrix(render_camera.projection(), expected_projection);
    check_matrix(render_camera.inverse_projection(), math::inverse(expected_projection));
    check_matrix(render_camera.view_projection(), math::mul(expected_view, expected_projection));
    check_matrix(render_camera.inverse_view_projection(), math::inverse(math::mul(expected_view, expected_projection)));
}

TEST_CASE("an orthographic camera builds the orthographic reversed-Z projection from its component")
{
    transform::InitInfo transform{.position = {-2.f, 6.f, 1.f}};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());

    const render::Camera component{
        .projection = render::Projection::orthographic,
        .up = {.x = 0.f, .y = 1.f, .z = 0.f},
        .field_of_view = 0.25f,
        .aspect_ratio = 16.f / 10.f,
        .view_width = 800.f,
        .view_height = 600.f,
        .near_z = 0.5f,
        .far_z = 400.f};
    game_entity::world().add(entity.value.get_id(), component);

    const std::optional<graphics::camera::RenderCamera> found{graphics::camera::camera_of(entity.value.get_id())};
    REQUIRE(found.has_value());
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): the REQUIRE above checks it
    const graphics::camera::RenderCamera &render_camera{found.value()};

    CHECK(render_camera.projection_type() == render::Projection::orthographic);
    CHECK(is_near(render_camera.near_z(), component.near_z));
    CHECK(is_near(render_camera.far_z(), component.far_z));
    CHECK(is_near(render_camera.view_width(), component.view_width));
    CHECK(is_near(render_camera.view_height(), component.view_height));

    const math::v3 position{.x = -2.f, .y = 6.f, .z = 1.f};
    CHECK(is_near_v3(as_v3(render_camera.position()), position));

    const math::mat expected_view{math::look_to_rh(
        math::load(position),
        math::load(math::v3{.x = 0.f, .y = 0.f, .z = 1.f}),
        math::load(math::v3{.x = 0.f, .y = 1.f, .z = 0.f}))};
    const math::mat expected_projection{
        math::orthographic_rh(component.view_width, component.view_height, component.far_z, component.near_z)};

    check_matrix(render_camera.view(), expected_view);
    check_matrix(render_camera.projection(), expected_projection);
    check_matrix(render_camera.inverse_projection(), math::inverse(expected_projection));
    check_matrix(render_camera.view_projection(), math::mul(expected_view, expected_projection));
    check_matrix(render_camera.inverse_view_projection(), math::inverse(math::mul(expected_view, expected_projection)));
}

TEST_CASE("camera_of returns nothing for an invalid or dead entity or one without the component")
{
    CHECK_FALSE(graphics::camera::camera_of(id::invalid_id).has_value());

    transform::InitInfo transform{};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());
    CHECK_FALSE(graphics::camera::camera_of(entity.value.get_id()).has_value());

    transform::InitInfo dead_transform{};
    const ScopedEntity dead_entity{create_entity(dead_transform)};
    REQUIRE(dead_entity.value.is_valid());
    game_entity::world().add(dead_entity.value.get_id(), render::Camera{});
    CHECK(graphics::camera::camera_of(dead_entity.value.get_id()).has_value());

    const id::id_type dead_id{static_cast<id::id_type>(dead_entity.value.get_id())};
    game_entity::remove(dead_entity.value.get_id());
    CHECK_FALSE(game_entity::is_alive(dead_entity.value.get_id()));
    CHECK_FALSE(graphics::camera::camera_of(dead_id).has_value());
}

TEST_SUITE_END();
