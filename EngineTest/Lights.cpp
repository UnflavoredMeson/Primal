// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Geometry.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/Light.h"
#include "EngineAPI/TransformComponent.h"
#include "Graphics/Renderer.h"
#include "Utilities/Math.h"
#include "Utilities/Utilities.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

constexpr bool random_lights{true};

using namespace primal;

auto create_one_game_entity(
    const math::v3 position,
    const math::v3 rotation,
    geometry::InitInfo *const geometry_info,
    const char *const script_name) -> game_entity::Entity;
auto remove_game_entity(const game_entity::EntityId id) -> void;

namespace
{
constexpr u64 left_set{0};
constexpr u64 right_set{1};
constexpr f32 inv_rand_max{1.f / RAND_MAX};

utl::vector<graphics::Light> lights;
utl::vector<graphics::Light> disabled_lights;

constexpr auto rgb_to_color(const u8 r, const u8 g, const u8 b) -> math::v3
{
    return {.x = static_cast<f32>(r) / 255.f, .y = static_cast<f32>(g) / 255.f, .z = static_cast<f32>(b) / 255.f};
}

auto random_float(const f32 min = 0.f) -> f32
{
    return std::max(min, static_cast<f32>(std::rand()) * inv_rand_max);
}

auto create_light(
    const math::v3 position,
    const math::v3 rotation,
    const graphics::Light::Type type,
    const u64 light_set_key) -> void
{
    const char *script_name{nullptr}; // { type == graphics::Light::Type::spot ? "rotator_script" : nullptr };
    const game_entity::EntityId entity_id{create_one_game_entity(position, rotation, nullptr, script_name).get_id()};

    graphics::LightInitInfo info{};
    info.entity_id = entity_id;
    info.type = type;
    info.light_set_key = light_set_key;
    info.intensity = 1.f;

    info.color = {.x = random_float(0.2f), .y = random_float(0.2f), .z = random_float(0.2f)};

    if constexpr (random_lights)
    {
        if (type == graphics::Light::Type::point)
        {
            info.point_params.range = random_float(0.5f) * 2.f;
            info.point_params.attenuation = {.x = 1, .y = 1, .z = 1};
        }
        else if (type == graphics::Light::Type::spot)
        {
            info.spot_params.range = random_float(0.5f) * 2.f;
            info.spot_params.umbra = (random_float(0.5f) - 0.4f) * math::pi;
            info.spot_params.penumbra = info.spot_params.umbra + (0.1f * math::pi);
            info.spot_params.attenuation = {.x = 1, .y = 1, .z = 1};
        }
    }
    else
    {
        if (type == graphics::Light::Type::point)
        {
            info.point_params.range = 1.f;
            info.point_params.attenuation = {.x = 1, .y = 1, .z = 1};
        }
        else if (type == graphics::Light::Type::spot)
        {
            info.spot_params.range = 2.f;
            info.spot_params.umbra = 0.1f * math::pi;
            info.spot_params.penumbra = info.spot_params.umbra + (0.1f * math::pi);
            info.spot_params.attenuation = {.x = 1, .y = 1, .z = 1};
        }
    }

    const graphics::Light light{graphics::create_light(info)};
    assert(light.is_valid());
    lights.push_back(light);
}

}

auto generate_lights() -> void
{
    graphics::create_light_set(left_set);
    graphics::create_light_set(right_set);

    // LEFT_SET
    graphics::LightInitInfo info{};
    info.entity_id = create_one_game_entity({}, {.x = 0, .y = 0, .z = 0}, nullptr, nullptr).get_id();
    info.type = graphics::Light::Type::directional;
    info.light_set_key = left_set;
    info.intensity = 1.f;
    info.color = rgb_to_color(174, 174, 174);

    lights.emplace_back(graphics::create_light(info));

    info.entity_id = create_one_game_entity({}, {.x = math::pi * 0.5f, .y = 0, .z = 0}, nullptr, nullptr).get_id();
    info.color = rgb_to_color(17, 27, 48);
    lights.emplace_back(graphics::create_light(info));

    info.entity_id = create_one_game_entity({}, {.x = -math::pi * 0.5f, .y = 0, .z = 0}, nullptr, nullptr).get_id();
    info.color = rgb_to_color(63, 47, 30);
    lights.emplace_back(graphics::create_light(info));

    // RIGHT_SET
    info.entity_id = create_one_game_entity({}, {.x = 0, .y = 0, .z = 0}, nullptr, nullptr).get_id();
    info.light_set_key = right_set;
    info.color = rgb_to_color(150, 100, 200);
    lights.emplace_back(graphics::create_light(info));

    info.entity_id = create_one_game_entity({}, {.x = math::pi * 0.5f, .y = 0, .z = 0}, nullptr, nullptr).get_id();
    info.color = rgb_to_color(17, 27, 48);
    lights.emplace_back(graphics::create_light(info));

    info.entity_id = create_one_game_entity({}, {.x = -math::pi * 0.5f, .y = 0, .z = 0}, nullptr, nullptr).get_id();
    info.color = rgb_to_color(163, 47, 30);
    lights.emplace_back(graphics::create_light(info));

    if constexpr (!random_lights)
    {
        create_light({.x = 0, .y = -3, .z = 0}, {}, graphics::Light::Type::point, left_set);
        create_light({.x = 0, .y = 0.2f, .z = 1.f}, {}, graphics::Light::Type::point, left_set);
        create_light({.x = 0, .y = 3, .z = 2.5f}, {}, graphics::Light::Type::point, left_set);
        create_light({.x = 0, .y = 0.1f, .z = 7}, {.x = 0, .y = 3.14f, .z = 0}, graphics::Light::Type::spot, left_set);
    }
    else
    {
        std::srand(37); // NOLINT(bugprone-random-generator-seed): deterministic renderer test placement.

        constexpr f32 scale1{2};
        constexpr math::v3 scale{.x = 1.f * scale1, .y = 0.5f * scale1, .z = 1.f * scale1};
        constexpr s32 dim{10};
        for (s32 x{-dim}; x < dim; ++x)
        {
            for (s32 y{0}; y < 2 * dim; ++y)
            {
                for (s32 z{-dim}; z < dim; ++z)
                {
                    create_light(
                        {.x = static_cast<f32>(x) * scale.x,
                         .y = static_cast<f32>(y) * scale.y,
                         .z = static_cast<f32>(z) * scale.z},
                        {.x = random_float() * 3.14f, .y = random_float() * 3.14f, .z = random_float() * 3.14f},
                        random_float() > 0.5f ? graphics::Light::Type::spot : graphics::Light::Type::point,
                        left_set);
                    create_light(
                        {.x = static_cast<f32>(x) * scale.x,
                         .y = static_cast<f32>(y) * scale.y,
                         .z = static_cast<f32>(z) * scale.z},
                        {.x = random_float() * 3.14f, .y = random_float() * 3.14f, .z = random_float() * 3.14f},
                        random_float() > 0.5f ? graphics::Light::Type::spot : graphics::Light::Type::point,
                        right_set);
                }
            }
        }
    }
}

auto remove_lights() -> void
{
    for (const auto &light : lights)
    {
        const game_entity::EntityId id{light.entity_id()};
        graphics::remove_light(light.get_id(), light.light_set_key());
        remove_game_entity(id);
    }

    for (const auto &light : disabled_lights)
    {
        const game_entity::EntityId id{light.entity_id()};
        graphics::remove_light(light.get_id(), light.light_set_key());
        remove_game_entity(id);
    }

    lights.clear();
    disabled_lights.clear();

    graphics::remove_light_set(left_set);
    graphics::remove_light_set(right_set);
}

auto test_lights(const f32) -> void
{
#if 0
    static f32 t{0};
    t += 0.05f;
    for (u32 i{ 0 }; i < static_cast<u32>(lights.size()); ++i)
    {
        f32 sine{std::sin(t + lights[i].get_id())};
        sine *= sine;
        lights[i].intensity(2.f * sine);
    }
#else
    u32 count{static_cast<u32>(random_float(0.1f) * 100)};
    for (u32 i{0}; i < count; ++i)
    {
        if (lights.empty())
        {
            break;
        }
        const u32 index{static_cast<u32>(random_float() * static_cast<f32>(lights.size() - 1))};
        const graphics::Light light{lights[index]};
        light.is_enabled(false);
        utl::erase_unordered(lights, index);
        disabled_lights.emplace_back(light);
    }

    count = static_cast<u32>(random_float(0.1f) * 50);
    for (u32 i{0}; i < count; ++i)
    {
        if (lights.empty())
        {
            break;
        }
        const u32 index{static_cast<u32>(random_float() * static_cast<f32>(lights.size() - 1))};
        const graphics::Light light{lights[index]};
        const game_entity::EntityId id{light.entity_id()};
        graphics::remove_light(light.get_id(), light.light_set_key());
        remove_game_entity(id);
        utl::erase_unordered(lights, index);
    }

    count = static_cast<u32>(random_float(0.1f) * 50);
    for (u32 i{0}; i < count; ++i)
    {
        if (disabled_lights.empty())
        {
            break;
        }
        const u32 index{static_cast<u32>(random_float() * static_cast<f32>(disabled_lights.size() - 1))};
        const graphics::Light light{disabled_lights[index]};
        const game_entity::EntityId id{light.entity_id()};
        graphics::remove_light(light.get_id(), light.light_set_key());
        remove_game_entity(id);
        utl::erase_unordered(disabled_lights, index);
    }

    count = static_cast<u32>(random_float(0.1f) * 100);
    for (u32 i{0}; i < count; ++i)
    {
        if (disabled_lights.empty())
        {
            break;
        }
        const u32 index{static_cast<u32>(random_float() * static_cast<f32>(disabled_lights.size() - 1))};
        const graphics::Light light{disabled_lights[index]};
        light.is_enabled(true);
        utl::erase_unordered(disabled_lights, index);
        lights.emplace_back(light);
    }

    constexpr f32 scale1{1};
    constexpr math::v3 scale{.x = 1.f * scale1, .y = 0.5f * scale1, .z = 1.f * scale1};
    count = static_cast<u32>(random_float(0.1f) * 50);

    for (u32 i{0}; i < count; ++i)
    {
        const math::v3 p1{
            .x = (random_float() * 2 - 1.f) * 13.f * scale.x,
            .y = random_float() * 2 * 13.f * scale.y,
            .z = (random_float() * 2 - 1.f) * 13.f * scale.z};
        const math::v3 p2{
            .x = (random_float() * 2 - 1.f) * 13.f * scale.x,
            .y = random_float() * 2 * 13.f * scale.y,
            .z = (random_float() * 2 - 1.f) * 13.f * scale.z};
        create_light(
            p1,
            {.x = random_float() * 3.14f, .y = random_float() * 3.14f, .z = random_float() * 3.14f},
            random_float() > 0.5f ? graphics::Light::Type::spot : graphics::Light::Type::point,
            left_set);
        create_light(
            p2,
            {.x = random_float() * 3.14f, .y = random_float() * 3.14f, .z = random_float() * 3.14f},
            random_float() > 0.5f ? graphics::Light::Type::spot : graphics::Light::Type::point,
            right_set);
    }

#endif
}
