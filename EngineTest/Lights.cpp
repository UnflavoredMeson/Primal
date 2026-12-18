// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/TransformComponent.h"
#include "Test.h"
#include "Utilities/Math.h"
#include "Utilities/Utilities.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

constexpr bool random_lights{true};

using namespace primal;

auto create_one_game_entity(const math::v3 position, const math::v3 rotation) -> game_entity::Entity;
auto remove_game_entity(const game_entity::EntityId id) -> void;

namespace
{
constexpr u64 left_set{0};
constexpr u64 right_set{1};
constexpr f32 inv_rand_max{1.f / RAND_MAX};

enum class LightType : u8
{
    directional,
    point,
    spot,
};

struct LightEntry
{
    game_entity::EntityId entity{id::invalid_id};
    LightType type{LightType::directional};
};

utl::vector<LightEntry> lights;
utl::vector<LightEntry> disabled_lights;

constexpr auto rgb_to_color(const u8 r, const u8 g, const u8 b) -> math::v3
{
    return {.x = static_cast<f32>(r) / 255.f, .y = static_cast<f32>(g) / 255.f, .z = static_cast<f32>(b) / 255.f};
}

auto random_float(const f32 min = 0.f) -> f32
{
    return std::max(min, static_cast<f32>(std::rand()) * inv_rand_max);
}

auto set_light_enabled(const LightEntry &light, const bool enabled) -> void
{
    ecs::World &world{game_entity::world()};
    switch (light.type)
    {
        case LightType::directional:
        {
            render::DirectionalLight *const component{world.write<render::DirectionalLight>(light.entity)};
            if (component != nullptr)
            {
                component->enabled = enabled;
            }
            break;
        }
        case LightType::point:
        {
            render::PointLight *const component{world.write<render::PointLight>(light.entity)};
            if (component != nullptr)
            {
                component->enabled = enabled;
            }
            break;
        }
        case LightType::spot:
        {
            render::SpotLight *const component{world.write<render::SpotLight>(light.entity)};
            if (component != nullptr)
            {
                component->enabled = enabled;
            }
            break;
        }
    }
}

auto create_directional_light(const math::v3 rotation, const math::v3 color, const u64 light_set_key) -> void
{
    const game_entity::EntityId entity_id{create_one_game_entity({}, rotation).get_id()};
    game_entity::world().add<render::DirectionalLight>(
        entity_id, render::DirectionalLight{.color = color, .intensity = 1.f, .light_set = light_set_key});
    lights.push_back(LightEntry{.entity = entity_id, .type = LightType::directional});
}

auto create_light(const math::v3 position, const math::v3 rotation, const LightType type, const u64 light_set_key)
    -> void
{
    const game_entity::EntityId entity_id{create_one_game_entity(position, rotation).get_id()};

    const math::v3 color{.x = random_float(0.2f), .y = random_float(0.2f), .z = random_float(0.2f)};
    f32 range{1.f};
    f32 umbra{0.1f * math::pi};
    f32 penumbra{umbra + (0.1f * math::pi)};
    const math::v3 attenuation{.x = 1.f, .y = 1.f, .z = 1.f};

    if constexpr (random_lights)
    {
        if (type == LightType::point)
        {
            range = random_float(0.5f) * 2.f;
        }
        else if (type == LightType::spot)
        {
            range = random_float(0.5f) * 2.f;
            umbra = (random_float(0.5f) - 0.4f) * math::pi;
            penumbra = umbra + (0.1f * math::pi);
        }
    }
    else
    {
        if (type == LightType::point)
        {
            range = 1.f;
        }
        else if (type == LightType::spot)
        {
            range = 2.f;
        }
    }

    ecs::World &world{game_entity::world()};
    if (type == LightType::point)
    {
        world.add<render::PointLight>(
            entity_id,
            render::PointLight{
                .color = color,
                .intensity = 1.f,
                .attenuation = attenuation,
                .range = range,
                .light_set = light_set_key});
    }
    else if (type == LightType::spot)
    {
        world.add<render::SpotLight>(
            entity_id,
            render::SpotLight{
                .color = color,
                .intensity = 1.f,
                .attenuation = attenuation,
                .range = range,
                .umbra = umbra,
                .penumbra = penumbra,
                .light_set = light_set_key});
    }
    else
    {
        world.add<render::DirectionalLight>(
            entity_id, render::DirectionalLight{.color = color, .intensity = 1.f, .light_set = light_set_key});
    }
    lights.push_back(LightEntry{.entity = entity_id, .type = type});
}

}

auto generate_lights() -> void
{
    // LEFT_SET
    create_directional_light({.x = 0, .y = 0, .z = 0}, rgb_to_color(174, 174, 174), left_set);
    create_directional_light({.x = math::pi * 0.5f, .y = 0, .z = 0}, rgb_to_color(17, 27, 48), left_set);
    create_directional_light({.x = -math::pi * 0.5f, .y = 0, .z = 0}, rgb_to_color(63, 47, 30), left_set);

    // RIGHT_SET
    create_directional_light({.x = 0, .y = 0, .z = 0}, rgb_to_color(150, 100, 200), right_set);
    create_directional_light({.x = math::pi * 0.5f, .y = 0, .z = 0}, rgb_to_color(17, 27, 48), right_set);
    create_directional_light({.x = -math::pi * 0.5f, .y = 0, .z = 0}, rgb_to_color(163, 47, 30), right_set);

    if constexpr (!random_lights)
    {
        create_light({.x = 0, .y = -3, .z = 0}, {}, LightType::point, left_set);
        create_light({.x = 0, .y = 0.2f, .z = 1.f}, {}, LightType::point, left_set);
        create_light({.x = 0, .y = 3, .z = 2.5f}, {}, LightType::point, left_set);
        create_light({.x = 0, .y = 0.1f, .z = 7}, {.x = 0, .y = 3.14f, .z = 0}, LightType::spot, left_set);
    }
    else
    {
        std::srand(37); // NOLINT(bugprone-random-generator-seed): deterministic renderer test placement.

        // The light count: PRIMAL_TEST_LIGHTS=n makes about n point and spot lights per set (the default is 8000).
        // A measurement wants a scene whose lights do not drown the render items.
        const u32 light_count{test_env_u32("PRIMAL_TEST_LIGHTS", 8000)};
        s32 dim{10};
        if (light_count != 8000)
        {
            u32 side{1};
            while (side * side * side < light_count)
            {
                ++side;
            }
            dim = static_cast<s32>((side + 1) / 2);
        }
        const u32 side_lights{static_cast<u32>(2 * dim)};
        log::info(
            log::Category::test,
            "{} point and spot lights per set (PRIMAL_TEST_LIGHTS)",
            side_lights * side_lights * side_lights);

        constexpr f32 scale1{2};
        constexpr math::v3 scale{.x = 1.f * scale1, .y = 0.5f * scale1, .z = 1.f * scale1};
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
                        random_float() > 0.5f ? LightType::spot : LightType::point,
                        left_set);
                    create_light(
                        {.x = static_cast<f32>(x) * scale.x,
                         .y = static_cast<f32>(y) * scale.y,
                         .z = static_cast<f32>(z) * scale.z},
                        {.x = random_float() * 3.14f, .y = random_float() * 3.14f, .z = random_float() * 3.14f},
                        random_float() > 0.5f ? LightType::spot : LightType::point,
                        right_set);
                }
            }
        }
    }
}

auto remove_lights() -> void
{
    for (const LightEntry &light : lights)
    {
        remove_game_entity(light.entity);
    }

    for (const LightEntry &light : disabled_lights)
    {
        remove_game_entity(light.entity);
    }

    lights.clear();
    disabled_lights.clear();
}

auto test_lights(const f32) -> void
{
#if 0
    static f32 t{0};
    t += 0.05f;
    for (u32 i{0}; i < static_cast<u32>(lights.size()); ++i)
    {
        f32 sine{std::sin(t + lights[i].entity)};
        sine *= sine;
        ecs::World &world{game_entity::world()};
        switch (lights[i].type)
        {
            case LightType::directional:
            {
                if (render::DirectionalLight *const light{world.write<render::DirectionalLight>(lights[i].entity)})
                {
                    light->intensity = 2.f * sine;
                }
                break;
            }
            case LightType::point:
            {
                if (render::PointLight *const light{world.write<render::PointLight>(lights[i].entity)})
                {
                    light->intensity = 2.f * sine;
                }
                break;
            }
            case LightType::spot:
            {
                if (render::SpotLight *const light{world.write<render::SpotLight>(lights[i].entity)})
                {
                    light->intensity = 2.f * sine;
                }
                break;
            }
        }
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
        const LightEntry light{lights[index]};
        set_light_enabled(light, false);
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
        const LightEntry light{lights[index]};
        remove_game_entity(light.entity);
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
        const LightEntry light{disabled_lights[index]};
        remove_game_entity(light.entity);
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
        const LightEntry light{disabled_lights[index]};
        set_light_enabled(light, true);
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
            random_float() > 0.5f ? LightType::spot : LightType::point,
            left_set);
        create_light(
            p2,
            {.x = random_float() * 3.14f, .y = random_float() * 3.14f, .z = random_float() * 3.14f},
            random_float() > 0.5f ? LightType::spot : LightType::point,
            right_set);
    }

#endif
}
