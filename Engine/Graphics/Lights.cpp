// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from Arash Khatami's Direct3D12/D3D12Light.cpp (moved from Direct3D12/D3D12Light.cpp); shared by both
// backends. The light sets are rebuilt each frame from the light components (render::DirectionalLight, PointLight,
// SpotLight, AmbientLight) instead of being kept as objects.
#include "Lights.h"

#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"
#include "Utilities/Vector.h"

#include <cassert>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace primal::graphics::light
{
namespace
{

// The backend's descriptor indices of textures (set by initialize()).
texture_indices_function texture_descriptor_indices{nullptr};

constexpr hlsl::AmbientLightParameters no_ambient_light{
    .Intensity = -1.f,
    .DiffuseSrvIndex = u32_invalid_id,
    .SpecularSrvIndex = u32_invalid_id,
    .BrdfLutSrvIndex = u32_invalid_id};

// One light set's shader data for this frame: only enabled lights, in the order the ECS visits them. The cullable
// arrays are parallel (one entry per point or spot light).
struct LightSet
{
    utl::vector<hlsl::DirectionalLightParameters> non_cullable;
    utl::vector<hlsl::LightParameters> cullable;
    utl::vector<hlsl::LightCullingLightInfo> culling_info;
    utl::vector<hlsl::Sphere> bounding_spheres;
    hlsl::AmbientLightParameters ambient{no_ambient_light};
    bool has_ambient{false};

    // Keeps the vectors' memory for the next frame.
    auto clear() -> void
    {
        non_cullable.clear();
        cullable.clear();
        culling_info.clear();
        bounding_spheres.clear();
        ambient = no_ambient_light;
        has_ambient = false;
    }
};

std::unordered_map<u64, LightSet> light_sets;
const LightSet empty_light_set{};

[[nodiscard]] auto find_set(const u64 light_set_key) -> const LightSet &
{
    const auto it{light_sets.find(light_set_key)};
    return it != light_sets.end() ? it->second : empty_light_set;
}

[[nodiscard]] auto entity_of(const ecs::entity_id entity) -> game_entity::Entity
{
    return game_entity::Entity{game_entity::EntityId{entity}};
}

auto calculate_cone_bounding_sphere(const hlsl::LightParameters &params, hlsl::Sphere &sphere) -> void
{
    const math::vec tip{math::load(params.Position)};
    const math::vec direction{math::load(params.Direction)};
    const f32 cone_cos{params.CosPenumbra};
    assert(cone_cos > -0.001f); // use a small negative value, so cos(180) wouldn't trigger the assertion.

    if (cone_cos >= 0.707107f)
    {
        sphere.Radius = params.Range / (2.f * cone_cos);
        math::store(sphere.Center, tip + sphere.Radius * direction);
    }
    else
    {
        math::store(sphere.Center, tip + cone_cos * params.Range * direction);
        const f32 cone_sin{std::sqrt(1.f - cone_cos * cone_cos)};
        sphere.Radius = cone_sin * params.Range;
    }
}

// A point or spot light: its parameters, its culling info and its bounding sphere.
auto add_cullable(LightSet &set, const hlsl::LightParameters &params, const bool is_spot) -> void
{
    hlsl::LightCullingLightInfo culling{};
    culling.Position = params.Position;
    culling.Range = params.Range;
    culling.CosPenumbra = -1.f; // a point light

    hlsl::Sphere sphere{};
    sphere.Center = params.Position;
    sphere.Radius = params.Range;

    if (is_spot)
    {
        culling.Direction = params.Direction;
        culling.CosPenumbra = params.CosPenumbra;
        calculate_cone_bounding_sphere(params, sphere);
    }

    set.cullable.push_back(params);
    set.culling_info.push_back(culling);
    set.bounding_spheres.push_back(sphere);
}

}

auto initialize(const texture_indices_function get_texture_descriptor_indices) -> bool
{
    assert(get_texture_descriptor_indices);
    texture_descriptor_indices = get_texture_descriptor_indices;
    return true;
}

auto shutdown() -> void
{
    light_sets.clear();
    texture_descriptor_indices = nullptr;
}

auto rebuild() -> void
{
    for (auto &[key, set] : light_sets)
    {
        set.clear();
    }

    ecs::World &world{game_entity::world()};

    world.each<const render::DirectionalLight>(
        [](const ecs::entity_id entity, const render::DirectionalLight &light)
        {
            if (!light.enabled)
            {
                return;
            }
            hlsl::DirectionalLightParameters params{};
            params.Direction = entity_of(entity).front();
            params.Intensity = light.intensity;
            params.Color = light.color;
            light_sets[light.light_set].non_cullable.push_back(params);
        });

    world.each<const render::PointLight>(
        [](const ecs::entity_id entity, const render::PointLight &light)
        {
            if (!light.enabled)
            {
                return;
            }
            hlsl::LightParameters params{};
            params.Position = entity_of(entity).position();
            params.Intensity = light.intensity;
            params.Color = light.color;
            params.Attenuation = light.attenuation;
            params.Range = light.range;
            add_cullable(light_sets[light.light_set], params, false);
        });

    world.each<const render::SpotLight>(
        [](const ecs::entity_id entity, const render::SpotLight &light)
        {
            if (!light.enabled)
            {
                return;
            }
            const game_entity::Entity light_entity{entity_of(entity)};
            hlsl::LightParameters params{};
            params.Position = light_entity.position();
            params.Direction = light_entity.front();
            params.Intensity = light.intensity;
            params.Color = light.color;
            params.Attenuation = light.attenuation;
            params.Range = light.range;
            params.CosUmbra = math::cos(light.umbra * 0.5f);
            params.CosPenumbra = math::cos(light.penumbra * 0.5f);
            add_cullable(light_sets[light.light_set], params, true);
        });

    world.each<const render::AmbientLight>(
        [](const ecs::entity_id, const render::AmbientLight &light)
        {
            LightSet &set{light_sets[light.light_set]};
            // A light set has one ambient light: the first enabled one.
            if (!light.enabled || set.has_ambient)
            {
                return;
            }
            if (texture_descriptor_indices == nullptr)
            {
                return; // no backend yet
            }
            const id::id_type texture_ids[]{light.diffuse_texture, light.specular_texture, light.brdf_lut_texture};
            u32 indices[3]{};
            texture_descriptor_indices(&texture_ids[0], 3, &indices[0]);
            set.ambient = {
                .Intensity = light.intensity,
                .DiffuseSrvIndex = indices[0],
                .SpecularSrvIndex = indices[1],
                .BrdfLutSrvIndex = indices[2]};
            set.has_ambient = true;
        });
}

auto ambient_light(const u64 light_set_key) -> hlsl::AmbientLightParameters
{
    return find_set(light_set_key).ambient;
}

auto non_cullable_light_count(const u64 light_set_key) -> u32
{
    return static_cast<u32>(find_set(light_set_key).non_cullable.size());
}

auto cullable_light_count(const u64 light_set_key) -> u32
{
    return static_cast<u32>(find_set(light_set_key).cullable.size());
}

auto light_count() -> u32
{
    u32 count{0};
    for (const auto &[key, set] : light_sets)
    {
        count += static_cast<u32>(set.non_cullable.size() + set.cullable.size()) + (set.has_ambient ? 1u : 0u);
    }
    return count;
}

auto light_set_count() -> u32
{
    u32 count{0};
    for (const auto &[key, set] : light_sets)
    {
        count += (!set.non_cullable.empty() || !set.cullable.empty() || set.has_ambient) ? 1u : 0u;
    }
    return count;
}

auto tile_count(const u32 width, const u32 height) -> math::u32v2
{
    constexpr u32 tile_size{hlsl::LightCullingTileSize};
    return {
        .x = static_cast<u32>(math::align_size_up<tile_size>(width)) / tile_size,
        .y = static_cast<u32>(math::align_size_up<tile_size>(height)) / tile_size};
}

auto light_grid_bytes(const math::u32v2 tiles) -> u32
{
    return static_cast<u32>(sizeof(math::u32v2)) * tiles.x * tiles.y;
}

auto index_list_bytes(const math::u32v2 tiles) -> u32
{
    return static_cast<u32>(sizeof(u32)) * hlsl::MaxAverageLightsPerTile * tiles.x * tiles.y;
}

auto LightBuffers::update(const u64 light_set_key) -> void
{
    const LightSet &set{find_set(light_set_key)};

    if (const u32 count{static_cast<u32>(set.non_cullable.size())})
    {
        const u32 needed_size{count * static_cast<u32>(sizeof(hlsl::DirectionalLightParameters))};
        if (size(non_cullable_light) < needed_size)
        {
            resize(non_cullable_light, needed_size);
        }
        std::memcpy(cpu_address(non_cullable_light), set.non_cullable.data(), needed_size);
    }

    if (const u32 count{static_cast<u32>(set.cullable.size())})
    {
        const u32 needed_light_buffer_size{count * static_cast<u32>(sizeof(hlsl::LightParameters))};
        const u32 needed_culling_buffer_size{count * static_cast<u32>(sizeof(hlsl::LightCullingLightInfo))};
        const u32 needed_spheres_buffer_size{count * static_cast<u32>(sizeof(hlsl::Sphere))};

        if (size(cullable_light) < needed_light_buffer_size)
        {
            // NOTE: we create buffers about 150% larger than needed to avoid recreating them
            //       everytime a few lights are added.
            resize(cullable_light, (needed_light_buffer_size * 3) >> 1);
            resize(culling_info, (needed_culling_buffer_size * 3) >> 1);
            resize(bounding_spheres, (needed_spheres_buffer_size * 3) >> 1);
        }

        std::memcpy(cpu_address(cullable_light), set.cullable.data(), needed_light_buffer_size);
        std::memcpy(cpu_address(culling_info), set.culling_info.data(), needed_culling_buffer_size);
        std::memcpy(cpu_address(bounding_spheres), set.bounding_spheres.data(), needed_spheres_buffer_size);
    }
}

}
