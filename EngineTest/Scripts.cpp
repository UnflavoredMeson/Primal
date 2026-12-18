// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Scripts.h"

#include "Components/Entity.h"
#include "Components/Transform.h"
#include "ECS/Ecs.h"
#include "EngineAPI/GameScript.h"
#include "EngineAPI/Input.h"
#include "Test.h"
#include "Utilities/Math.h"
#include "Utilities/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Scripts.generated.h"

using namespace primal;

namespace engine_test
{
namespace
{

struct CameraState
{
    game_entity::EntityId entity{id::invalid_id};
    math::v3 desired_position{};
    math::v3 desired_spherical{};
    math::v3 position{};
    math::v3 spherical{};
    f32 position_acceleration{0.f};
    bool move_position{false};
    bool move_rotation{false};
};

inline std::vector<game_entity::EntityId> camera_entities;
inline f32 frame_dt{0.f};

auto register_test_systems() -> void;

}

constexpr auto add(math::v3 a, math::v3 b) -> math::v3;
constexpr auto subtract(math::v3 a, math::v3 b) -> math::v3;
constexpr auto scale_vector(math::v3 vector, f32 value) -> math::v3;
constexpr auto length_sq(math::v3 vector) -> f32;

PRIMAL_COMPONENT(.name = "EngineTest::Rotator")
struct Rotator
{
    PRIMAL_GENERATED_BODY()
    math::v3 axis{.x = 0.f, .y = 1.f, .z = 0.f};
    f32 speed{0.f};
};

PRIMAL_COMPONENT(.name = "EngineTest::Wibbly")
struct Wibbly
{
    PRIMAL_GENERATED_BODY()
    f32 angle{0.f};
};

PRIMAL_GAME_SCRIPT(.name = "EngineTestSystems")
class EngineTestSystems : public script::GameScript
{
    PRIMAL_GENERATED_BODY()
  public:
    auto begin_play() -> void override
    {
        register_test_systems();
    }

    auto update(const f32 dt) -> void override
    {
        // PRIMAL_TEST_STATIC=1 freezes the scene: the rotators and the wobbly object do not move, so a picture can be
        // compared between two runs (the camera's seek is driven by the input, not by the time).
        frame_dt = test_env_bool("PRIMAL_TEST_STATIC", false) ? 0.f : dt;
    }
};

PRIMAL_GAME_SCRIPT(.name = "EngineTestCameraController")
class CameraController : public script::GameScript
{
    PRIMAL_GENERATED_BODY()
  public:
    auto begin_play() -> void override
    {
        _input_system.add_handler(input::InputSource::mouse, this, &CameraController::mouse_move);
        _input_system.add_handler(std::hash<std::string>{}("move"), this, &CameraController::on_move);

        for (const game_entity::EntityId id : camera_entities)
        {
            if (!game_entity::is_alive(id))
            {
                continue;
            }
            const game_entity::Entity entity{id};
            const math::v3 direction{entity.front()};
            const f32 theta{std::acos(direction.y)};
            const f32 phi{std::atan2(-direction.z, direction.x)};
            const math::v3 spherical{.x = theta - math::half_pi, .y = phi + math::half_pi, .z = 0.f};
            _cameras.emplace_back(
                CameraState{
                    .entity = id,
                    .desired_position = entity.position(),
                    .desired_spherical = spherical,
                    .position = entity.position(),
                    .spherical = spherical});
        }
    }

    auto update(const f32 dt) -> void override
    {
        if (_move_magnitude > math::epsilon)
        {
            const f32 fps_scale{dt / 0.016667f};
            for (CameraState &camera : _cameras)
            {
                const game_entity::Entity entity{camera.entity};
                const math::v3 delta{math::rotate(scale_vector(_move, 0.05f * fps_scale), entity.rotation())};
                if (camera.position_acceleration < 1.f)
                {
                    camera.position_acceleration += 0.02f * fps_scale;
                }
                camera.desired_position =
                    add(camera.desired_position, scale_vector(delta, camera.position_acceleration));
                camera.move_position = true;
            }
        }
        else
        {
            for (CameraState &camera : _cameras)
            {
                if (camera.move_position)
                {
                    camera.position_acceleration = 0.f;
                }
            }
        }

        for (CameraState &camera : _cameras)
        {
            if (camera.move_position || camera.move_rotation)
            {
                camera_seek(camera, dt);
            }
        }
    }

  private:
    auto on_move(const u64, const input::InputValue &value) -> void
    {
        _move = value.current;
        _move_magnitude = length_sq(_move);
    }

    auto mouse_move(const input::InputSource::Type, const input::InputCode code, const input::InputValue &mouse_pos)
        -> void
    {
        if (code != input::InputCode::mouse_position)
        {
            return;
        }
        input::InputValue value;
        input::get(input::InputSource::mouse, input::InputCode::mouse_left, value);
        if (value.current.z == 0.f)
        {
            return;
        }

        const f32 scale{0.005f};
        const f32 dx{(mouse_pos.current.x - mouse_pos.previous.x) * scale};
        const f32 dy{(mouse_pos.current.y - mouse_pos.previous.y) * scale};
        for (CameraState &camera : _cameras)
        {
            camera.desired_spherical.x += dy;
            camera.desired_spherical.y -= dx;
            camera.desired_spherical.x =
                math::clamp(camera.desired_spherical.x, 0.0001f - math::half_pi, math::half_pi - 0.0001f);
            camera.move_rotation = true;
        }
    }

    auto camera_seek(CameraState &camera, const f32 dt) -> void
    {
        const math::v3 position_delta{subtract(camera.desired_position, camera.position)};
        const math::v3 rotation_delta{subtract(camera.desired_spherical, camera.spherical)};
        camera.move_position = length_sq(position_delta) > math::epsilon;
        camera.move_rotation = length_sq(rotation_delta) > math::epsilon;
        const f32 scale{0.2f * dt / 0.016667f};
        const game_entity::Entity entity{camera.entity};

        if (camera.move_position)
        {
            camera.position = add(camera.position, scale_vector(position_delta, scale));
            entity.set_position(camera.position);
        }
        if (camera.move_rotation)
        {
            camera.spherical = add(camera.spherical, scale_vector(rotation_delta, scale));
            camera.spherical.x = math::clamp(camera.spherical.x, 0.0001f - math::half_pi, math::half_pi - 0.0001f);
            entity.set_rotation(math::quat_from_euler(camera.spherical));
        }
    }

    input::InputSystem<CameraController> _input_system{};
    std::vector<CameraState> _cameras;
    math::v3 _move{};
    f32 _move_magnitude{0.f};
};

constexpr auto add(const math::v3 a, const math::v3 b) -> math::v3
{
    return {.x = a.x + b.x, .y = a.y + b.y, .z = a.z + b.z};
}

constexpr auto subtract(const math::v3 a, const math::v3 b) -> math::v3
{
    return {.x = a.x - b.x, .y = a.y - b.y, .z = a.z - b.z};
}

constexpr auto scale_vector(const math::v3 vector, const f32 value) -> math::v3
{
    return {.x = vector.x * value, .y = vector.y * value, .z = vector.z * value};
}

constexpr auto length_sq(const math::v3 vector) -> f32
{
    return vector.x * vector.x + vector.y * vector.y + vector.z * vector.z;
}

namespace
{

auto register_test_systems() -> void
{
    static const ecs::SystemId rotator_system{game_entity::world().add_system<Rotator, transform::Rotation>(
        "EngineTest.Rotator",
        std::to_underlying(game_entity::SystemGroup::game_update),
        [](const ecs::ChunkView &view)
        {
            const Rotator *const rotators{view.read<Rotator>()};
            transform::Rotation *const rotations{view.write<transform::Rotation>()};
            for (u32 row{0}; row < view.count(); ++row)
            {
                const math::v3 euler{scale_vector(rotators[row].axis, rotators[row].speed * frame_dt)};
                rotations[row].value = math::quat_multiply(math::quat_from_euler(euler), rotations[row].value);
            }
        })};
    static const ecs::SystemId wibbly_system{
        game_entity::world().add_system<Wibbly, transform::Position, transform::Rotation>(
            "EngineTest.Wibbly",
            std::to_underlying(game_entity::SystemGroup::game_update),
            [](const ecs::ChunkView &view)
            {
                Wibbly *const wibblies{view.write<Wibbly>()};
                transform::Position *const positions{view.write<transform::Position>()};
                transform::Rotation *const rotations{view.write<transform::Rotation>()};
                for (u32 row{0}; row < view.count(); ++row)
                {
                    Wibbly &wibbly{wibblies[row]};
                    wibbly.angle -= 0.01f * frame_dt * math::two_pi;
                    if (wibbly.angle < -math::two_pi)
                    {
                        wibbly.angle += math::two_pi;
                    }
                    f32 x{wibbly.angle * 2.f - math::pi};
                    const f32 s1{
                        0.05f * std::sin(x) *
                        std::sin(std::sin(x / 1.62f) + std::sin(1.62f * x) + std::sin(3.24f * x))};
                    x = wibbly.angle;
                    const f32 s2{
                        0.05f * std::sin(x) *
                        std::sin(std::sin(x / 1.62f) + std::sin(1.62f * x) + std::sin(3.24f * x))};
                    rotations[row].value = math::quat_from_euler({.x = s1, .y = 0.f, .z = s2});
                    positions[row].value.y =
                        1.3f +
                        0.2f * std::sin(x) * std::sin(std::sin(x / 1.62f) + std::sin(1.62f * x) + std::sin(3.24f * x));
                }
            })};
    static_cast<void>(rotator_system);
    static_cast<void>(wibbly_system);
}

}

auto register_camera(const game_entity::EntityId entity) -> void
{
    camera_entities.emplace_back(entity);
}

auto unregister_camera(const game_entity::EntityId entity) -> void
{
    std::erase(camera_entities, entity);
}

auto add_rotator(const game_entity::EntityId entity, const math::v3 axis, const f32 speed) -> void
{
    game_entity::world().add(entity, Rotator{.axis = axis, .speed = speed});
}

auto add_wibbly_wobbly(const game_entity::EntityId entity) -> void
{
    game_entity::world().add(entity, Wibbly{});
}

}
