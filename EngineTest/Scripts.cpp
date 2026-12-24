// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Scripts.h"

#include "EngineAPI/Input.h"
#include "Test.h"
#include "Utilities/Math.h"

#include <cmath>
#include <functional>
#include <string>

using namespace primal;

namespace engine_test
{
namespace
{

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

// The time that the moving things of the scene see.
auto scene_time(const f32 dt) -> f32
{
    static const bool is_static{test_env_bool("PRIMAL_TEST_STATIC", false)};
    return is_static ? 0.f : dt;
}

class Rotator : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(Rotator, actor::Behavior)
  public:
    Rotator(const actor::BehaviorInit &init, const math::v3 axis, const f32 speed)
        : Behavior{init}
        , _axis{axis}
        , _speed{speed}
    {
    }

    auto update(const f32 dt) -> void override
    {
        const math::v3 euler{scale_vector(_axis, _speed * scene_time(dt))};
        owner().set_rotation(math::quat_multiply(math::quat_from_euler(euler), owner().rotation()));
    }

  private:
    math::v3 _axis;
    f32 _speed;
};

class WibblyWobbly : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(WibblyWobbly, actor::Behavior)
  public:
    using Behavior::Behavior;

    auto update(const f32 dt) -> void override
    {
        _angle -= 0.01f * scene_time(dt) * math::two_pi;
        if (_angle < -math::two_pi)
        {
            _angle += math::two_pi;
        }
        owner().set_rotation(
            math::quat_from_euler(
                {.x = 0.05f * wobble(_angle * 2.f - math::pi), .y = 0.f, .z = 0.05f * wobble(_angle)}));
        math::v3 position{owner().position()};
        position.y = 1.3f + 0.2f * wobble(_angle);
        owner().set_position(position);
    }

  private:
    static auto wobble(const f32 x) -> f32
    {
        return std::sin(x) * std::sin(std::sin(x / 1.62f) + std::sin(1.62f * x) + std::sin(3.24f * x));
    }

    f32 _angle{0.f};
};

class CameraController : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(CameraController, actor::Behavior)
  public:
    explicit CameraController(const actor::BehaviorInit &init)
        : Behavior{init}
    {
        _input_system.add_handler(input::InputSource::mouse, this, &CameraController::mouse_move);
        _input_system.add_handler(std::hash<std::string>{}("move"), this, &CameraController::on_move);
    }

    auto begin_play() -> void override
    {
        const math::v3 direction{owner().root()->entity().front()};
        const f32 theta{std::acos(direction.y)};
        const f32 phi{std::atan2(-direction.z, direction.x)};
        _spherical = _desired_spherical = {.x = theta - math::half_pi, .y = phi + math::half_pi, .z = 0.f};
        _position = _desired_position = owner().position();
    }

    auto update(const f32 dt) -> void override
    {
        if (_move_magnitude > math::epsilon)
        {
            const f32 fps_scale{dt / 0.016667f};
            const math::v3 delta{math::rotate(scale_vector(_move, 0.05f * fps_scale), owner().rotation())};
            if (_position_acceleration < 1.f)
            {
                _position_acceleration += 0.02f * fps_scale;
            }
            _desired_position = add(_desired_position, scale_vector(delta, _position_acceleration));
            _move_position = true;
        }
        else if (_move_position)
        {
            _position_acceleration = 0.f;
        }

        if (_move_position || _move_rotation)
        {
            camera_seek(dt);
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
        _desired_spherical.x = math::clamp(_desired_spherical.x + dy, 0.0001f - math::half_pi, math::half_pi - 0.0001f);
        _desired_spherical.y -= dx;
        _move_rotation = true;
    }

    auto camera_seek(const f32 dt) -> void
    {
        const math::v3 position_delta{subtract(_desired_position, _position)};
        const math::v3 rotation_delta{subtract(_desired_spherical, _spherical)};
        _move_position = length_sq(position_delta) > math::epsilon;
        _move_rotation = length_sq(rotation_delta) > math::epsilon;
        const f32 scale{0.2f * dt / 0.016667f};

        if (_move_position)
        {
            _position = add(_position, scale_vector(position_delta, scale));
            owner().set_position(_position);
        }
        if (_move_rotation)
        {
            _spherical = add(_spherical, scale_vector(rotation_delta, scale));
            _spherical.x = math::clamp(_spherical.x, 0.0001f - math::half_pi, math::half_pi - 0.0001f);
            owner().set_rotation(math::quat_from_euler(_spherical));
        }
    }

    input::InputSystem<CameraController> _input_system{};
    math::v3 _desired_position{};
    math::v3 _desired_spherical{};
    math::v3 _position{};
    math::v3 _spherical{};
    math::v3 _move{};
    f32 _move_magnitude{0.f};
    f32 _position_acceleration{0.f};
    bool _move_position{false};
    bool _move_rotation{false};
};

}

auto add_rotator(actor::Actor &actor, const math::v3 axis, const f32 speed) -> void
{
    actor.add_behavior<Rotator>(axis, speed);
}

auto add_wibbly_wobbly(actor::Actor &actor) -> void
{
    actor.add_behavior<WibblyWobbly>();
}

auto add_camera_controller(actor::Actor &actor) -> void
{
    actor.add_behavior<CameraController>();
}

}
