// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "Components/Script.h"
#include "Components/Transform.h"
#include "EngineAPI/Input.h"
#include "Utilities/Math.h"

#include <cmath>

using namespace primal;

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

}

class rotator_script;
REGISTER_SCRIPT(rotator_script);
class rotator_script : public script::EntityScript
{
  public:
    constexpr explicit rotator_script(const game_entity::Entity entity)
        : script::EntityScript{entity}
    {
    }

    auto begin_play() -> void override
    {
    }
    auto update(const f32 dt) -> void override
    {
        _angle += 0.1f * dt * math::two_pi;
        if (_angle > math::two_pi)
        {
            _angle -= math::two_pi;
        }
        const math::v3 rot{.x = 0.f, .y = _angle, .z = 0.f};
        const math::v4 rot_quat{math::quat_from_euler(rot)};
        set_rotation(rot_quat);
    }

  private:
    f32 _angle{0.f};
};

class fan_script;
REGISTER_SCRIPT(fan_script);
class fan_script : public script::EntityScript
{
  public:
    constexpr explicit fan_script(const game_entity::Entity entity)
        : script::EntityScript{entity}
    {
    }

    auto begin_play() -> void override
    {
    }
    auto update(const f32 dt) -> void override
    {
        _angle -= 1.f * dt * math::two_pi;
        if (_angle > math::two_pi)
        {
            _angle += math::two_pi;
        }
        const math::v3 rot{.x = _angle, .y = 0.f, .z = 0.f};
        const math::v4 rot_quat{math::quat_from_euler(rot)};
        set_rotation(rot_quat);
    }

  private:
    f32 _angle{0.f};
};

class wibbly_wobbly_script;
REGISTER_SCRIPT(wibbly_wobbly_script);
class wibbly_wobbly_script : public script::EntityScript
{
  public:
    constexpr explicit wibbly_wobbly_script(const game_entity::Entity entity)
        : script::EntityScript{entity}
    {
    }

    auto begin_play() -> void override
    {
    }
    auto update(const f32 dt) -> void override
    {
        _angle -= 0.01f * dt * math::two_pi;
        if (_angle > math::two_pi)
        {
            _angle += math::two_pi;
        }
        f32 x{_angle * 2.f - math::pi};
        const f32 s1{0.05f * std::sin(x) * std::sin(std::sin(x / 1.62f) + std::sin(1.62f * x) + std::sin(3.24f * x))};
        x = _angle;
        const f32 s2{0.05f * std::sin(x) * std::sin(std::sin(x / 1.62f) + std::sin(1.62f * x) + std::sin(3.24f * x))};

        const math::v3 rot{.x = s1, .y = 0.f, .z = s2};
        const math::v4 rot_quat{math::quat_from_euler(rot)};
        set_rotation(rot_quat);
        math::v3 pos{position()};
        pos.y = 1.3f + 0.2f * std::sin(x) * std::sin(std::sin(x / 1.62f) + std::sin(1.62f * x) + std::sin(3.24f * x));
        set_position(pos);
    }

  private:
    f32 _angle{0.f};
};

class camera_script;
REGISTER_SCRIPT(camera_script);
class camera_script : public script::EntityScript
{
  public:
    explicit camera_script(const game_entity::Entity entity)
        : script::EntityScript{entity}
    {
        _input_system.add_handler(input::InputSource::mouse, this, &camera_script::mouse_move);

        const u64 binding{std::hash<std::string>{}("move")};
        _input_system.add_handler(binding, this, &camera_script::on_move);

        _position = position();
        _desired_position = _position;

        const math::v3 dir{front()};
        const f32 theta{std::acos(dir.y)};
        const f32 phi{std::atan2(-dir.z, dir.x)};
        _spherical = {.x = theta - math::half_pi, .y = phi + math::half_pi, .z = 0.f};
        _desired_spherical = _spherical;
    }

    auto begin_play() -> void override
    {
    }
    auto update(const f32 dt) -> void override
    {
        if (_move_magnitude > math::epsilon)
        {
            const f32 fps_scale{dt / 0.016667f};
            const math::v3 d{math::rotate(scale_vector(_move, 0.05f * fps_scale), rotation())};
            if (_position_acceleration < 1.f)
            {
                _position_acceleration += (0.02f * fps_scale);
            }
            _desired_position = add(_desired_position, scale_vector(d, _position_acceleration));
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
        if (code == input::InputCode::mouse_position)
        {
            input::InputValue value;
            input::get(input::InputSource::mouse, input::InputCode::mouse_left, value);
            if (value.current.z == 0.f)
            {
                return;
            }

            const f32 scale{0.005f};
            const f32 dx{(mouse_pos.current.x - mouse_pos.previous.x) * scale};
            const f32 dy{(mouse_pos.current.y - mouse_pos.previous.y) * scale};

            _desired_spherical.x += dy;
            _desired_spherical.y -= dx;
            _desired_spherical.x = math::clamp(_desired_spherical.x, 0.0001f - math::half_pi, math::half_pi - 0.0001f);

            _move_rotation = true;
        }
    }

    auto camera_seek(const f32 dt) -> void
    {
        const math::v3 p{subtract(_desired_position, _position)};
        const math::v3 o{subtract(_desired_spherical, _spherical)};

        _move_position = length_sq(p) > math::epsilon;
        _move_rotation = length_sq(o) > math::epsilon;

        const f32 scale{0.2f * dt / 0.016667f};

        if (_move_position)
        {
            _position = add(_position, scale_vector(p, scale));
            set_position(_position);
        }

        if (_move_rotation)
        {
            _spherical = add(_spherical, scale_vector(o, scale));
            _spherical.x = math::clamp(_spherical.x, 0.0001f - math::half_pi, math::half_pi - 0.0001f);
            set_rotation(math::quat_from_euler(_spherical));
        }
    }

    input::InputSystem<camera_script> _input_system{};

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
