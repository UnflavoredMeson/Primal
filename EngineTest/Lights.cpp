// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineAPI/Actor.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"
#include "RendererActors.h"
#include "Test.h"
#include "Utilities/Math.h"
#include "Utilities/Utilities.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

constexpr bool random_lights{true};

using namespace primal;

namespace
{
constexpr u64 left_set{0};
constexpr u64 right_set{1};
constexpr f32 inv_rand_max{1.f / RAND_MAX};

using directional_light_actor = engine_test::SinglePartActor<actor::DirectionalLightPart>;
using point_light_actor = engine_test::SinglePartActor<actor::PointLightPart>;
using spot_light_actor = engine_test::SinglePartActor<actor::SpotLightPart>;

enum class LightType : u8
{
    point,
    spot,
};

utl::vector<actor::ActorId> lights;
utl::vector<actor::ActorId> disabled_lights;

constexpr auto rgb_to_color(const u8 r, const u8 g, const u8 b) -> math::v3
{
    return {.x = static_cast<f32>(r) / 255.f, .y = static_cast<f32>(g) / 255.f, .z = static_cast<f32>(b) / 255.f};
}

auto random_float(const f32 min = 0.f) -> f32
{
    return std::max(min, static_cast<f32>(std::rand()) * inv_rand_max);
}

// Calls change(part) with the light part of the actor.
template <class Function>
auto change_light(const actor::ActorId id, const Function &change) -> void
{
    if (const directional_light_actor *const sun{actor::ActorRef<directional_light_actor>{id}.get()})
    {
        change(sun->part());
    }
    else if (const point_light_actor *const lamp{actor::ActorRef<point_light_actor>{id}.get()})
    {
        change(lamp->part());
    }
    else if (const spot_light_actor *const spot{actor::ActorRef<spot_light_actor>{id}.get()})
    {
        change(spot->part());
    }
}

auto set_light_enabled(const actor::ActorId light, const bool enabled) -> void
{
    change_light(light, [enabled](const auto &part) { part.set_enabled(enabled); });
}

auto create_directional_light(const math::v3 rotation, const math::v3 color, const u64 light_set_key) -> void
{
    lights.push_back(
        actor::spawn<directional_light_actor>(
            engine_test::spawn_info("Directional light", {}, rotation),
            render::DirectionalLight{.color = color, .intensity = 1.f, .light_set = light_set_key})
            .id());
}

auto create_light(const math::v3 position, const math::v3 rotation, const LightType type, const u64 light_set_key)
    -> void
{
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

    if (type == LightType::point)
    {
        lights.push_back(
            actor::spawn<point_light_actor>(
                engine_test::spawn_info("Point light", position, rotation),
                render::PointLight{
                    .color = color,
                    .intensity = 1.f,
                    .attenuation = attenuation,
                    .range = range,
                    .light_set = light_set_key})
                .id());
    }
    else
    {
        lights.push_back(
            actor::spawn<spot_light_actor>(
                engine_test::spawn_info("Spotlight", position, rotation),
                render::SpotLight{
                    .color = color,
                    .intensity = 1.f,
                    .attenuation = attenuation,
                    .range = range,
                    .umbra = umbra,
                    .penumbra = penumbra,
                    .light_set = light_set_key})
                .id());
    }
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

// The actors themselves went with actor::destroy_all().
auto remove_lights() -> void
{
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
        f32 sine{std::sin(t + static_cast<f32>(i))};
        sine *= sine;
        change_light(lights[i], [sine](const auto &part) { part.set_intensity(2.f * sine); });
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
        const actor::ActorId light{lights[index]};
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
        const actor::ActorId light{lights[index]};
        actor::destroy(light);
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
        const actor::ActorId light{disabled_lights[index]};
        actor::destroy(light);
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
        const actor::ActorId light{disabled_lights[index]};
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
