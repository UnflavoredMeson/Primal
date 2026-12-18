// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/Lights.h"
#include "Graphics/Shaders/SharedTypes.h"

#include <doctest.h>

#include <array>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

using namespace primal;

TEST_SUITE_BEGIN("graphics lights");

namespace
{

constexpr f32 value_tolerance{1e-4f};

auto is_near(const f32 value, const f32 expected, const f32 tolerance = value_tolerance) -> bool
{
    return std::abs(value - expected) <= tolerance;
}

std::array<id::id_type, 3> last_texture_ids{};
u32 last_texture_id_count{0};
u32 texture_callback_calls{0};

auto fake_texture_indices(const id::id_type *const texture_ids, const u32 id_count, u32 *const indices) -> void
{
    ++texture_callback_calls;
    last_texture_id_count = id_count;
    for (u32 i{0}; i < id_count && i < static_cast<u32>(last_texture_ids.size()); ++i)
    {
        last_texture_ids[i] = texture_ids[i];
        indices[i] = texture_ids[i] * 10 + i;
    }
}

struct ScopedLightModule
{
    ScopedLightModule()
    {
        last_texture_ids = {};
        last_texture_id_count = 0;
        texture_callback_calls = 0;
        CHECK(graphics::light::initialize(fake_texture_indices));
    }

    ~ScopedLightModule()
    {
        graphics::light::shutdown();
    }

    ScopedLightModule(const ScopedLightModule &) = delete;
    auto operator=(const ScopedLightModule &) -> ScopedLightModule & = delete;
    ScopedLightModule(ScopedLightModule &&) = delete;
    auto operator=(ScopedLightModule &&) -> ScopedLightModule & = delete;
};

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

class TestLightBuffers final : public graphics::light::LightBuffers
{
  public:
    auto cullable_parameters(const u32 count) const -> std::vector<graphics::hlsl::LightParameters>
    {
        std::vector<graphics::hlsl::LightParameters> result(count);
        std::memcpy(
            result.data(),
            _buffers[std::to_underlying(cullable_light)].data(),
            count * static_cast<u32>(sizeof(graphics::hlsl::LightParameters)));
        return result;
    }

  protected:
    [[nodiscard]] auto size(const Type type) const -> u32 override
    {
        return static_cast<u32>(_buffers[std::to_underlying(type)].size());
    }

    auto resize(const Type type, const u32 bytes) -> void override
    {
        _buffers[std::to_underlying(type)].resize(bytes);
    }

    [[nodiscard]] auto cpu_address(const Type type) const -> u8 * override
    {
        return _buffers[std::to_underlying(type)].data();
    }

  private:
    mutable std::array<std::vector<u8>, std::to_underlying(count)> _buffers{};
};

}

TEST_CASE("light sets count enabled lights by type and key")
{
    const ScopedLightModule module{};
    transform::InitInfo transform{};
    const ScopedEntity directional{create_entity(transform)};
    const ScopedEntity point{create_entity(transform)};
    const ScopedEntity spot{create_entity(transform)};
    const ScopedEntity ambient{create_entity(transform)};
    REQUIRE(directional.value.is_valid());
    REQUIRE(point.value.is_valid());
    REQUIRE(spot.value.is_valid());
    REQUIRE(ambient.value.is_valid());

    ecs::World &world{game_entity::world()};
    world.add(directional.value.get_id(), render::DirectionalLight{.light_set = 11, .enabled = true});
    world.add(point.value.get_id(), render::PointLight{.light_set = 11, .enabled = true});
    world.add(spot.value.get_id(), render::SpotLight{.light_set = 22, .enabled = true});
    world.add(ambient.value.get_id(), render::AmbientLight{.light_set = 22, .enabled = true});

    graphics::light::rebuild();

    CHECK(graphics::light::non_cullable_light_count(11) == 1);
    CHECK(graphics::light::cullable_light_count(11) == 1);
    CHECK(graphics::light::non_cullable_light_count(22) == 0);
    CHECK(graphics::light::cullable_light_count(22) == 1);
    CHECK(graphics::light::non_cullable_light_count(999) == 0);
    CHECK(graphics::light::cullable_light_count(999) == 0);
    CHECK(graphics::light::light_count() == 4);
    CHECK(graphics::light::light_set_count() == 2);
}

TEST_CASE("a disabled light is not counted")
{
    const ScopedLightModule module{};
    transform::InitInfo transform{};
    const ScopedEntity directional{create_entity(transform)};
    const ScopedEntity point{create_entity(transform)};
    const ScopedEntity spot{create_entity(transform)};
    const ScopedEntity ambient{create_entity(transform)};
    REQUIRE(directional.value.is_valid());
    REQUIRE(point.value.is_valid());
    REQUIRE(spot.value.is_valid());
    REQUIRE(ambient.value.is_valid());

    ecs::World &world{game_entity::world()};
    world.add(directional.value.get_id(), render::DirectionalLight{.light_set = 11, .enabled = false});
    world.add(point.value.get_id(), render::PointLight{.light_set = 11, .enabled = false});
    world.add(spot.value.get_id(), render::SpotLight{.light_set = 22, .enabled = false});
    world.add(ambient.value.get_id(), render::AmbientLight{.light_set = 22, .enabled = false});

    graphics::light::rebuild();

    CHECK(graphics::light::non_cullable_light_count(11) == 0);
    CHECK(graphics::light::cullable_light_count(11) == 0);
    CHECK(graphics::light::non_cullable_light_count(22) == 0);
    CHECK(graphics::light::cullable_light_count(22) == 0);
    CHECK(graphics::light::light_count() == 0);
    CHECK(graphics::light::light_set_count() == 0);
    CHECK(texture_callback_calls == 0);

    world.write<render::DirectionalLight>(directional.value.get_id())->enabled = true;
    graphics::light::rebuild();

    CHECK(graphics::light::non_cullable_light_count(11) == 1);
    CHECK(graphics::light::cullable_light_count(11) == 0);
    CHECK(graphics::light::non_cullable_light_count(22) == 0);
    CHECK(graphics::light::cullable_light_count(22) == 0);
    CHECK(graphics::light::light_count() == 1);
    CHECK(graphics::light::light_set_count() == 1);
}

TEST_CASE("the ambient light's descriptor indices come from the texture callback")
{
    const ScopedLightModule module{};
    transform::InitInfo transform{};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());

    const render::AmbientLight ambient{
        .intensity = 0.5f,
        .diffuse_texture = 21,
        .specular_texture = 22,
        .brdf_lut_texture = 23,
        .light_set = 7,
        .enabled = true};
    game_entity::world().add(entity.value.get_id(), ambient);

    graphics::light::rebuild();

    CHECK(texture_callback_calls == 1);
    CHECK(last_texture_id_count == 3);
    CHECK((last_texture_ids == std::array<id::id_type, 3>{21, 22, 23}));
    const graphics::hlsl::AmbientLightParameters parameters{graphics::light::ambient_light(7)};
    CHECK(is_near(parameters.Intensity, ambient.intensity));
    CHECK(parameters.DiffuseSrvIndex == 210);
    CHECK(parameters.SpecularSrvIndex == 221);
    CHECK(parameters.BrdfLutSrvIndex == 232);
    CHECK(graphics::light::light_count() == 1);
    CHECK(graphics::light::light_set_count() == 1);
}

TEST_CASE("a spot light's cone angles are the cosines of its half angles")
{
    const ScopedLightModule module{};
    transform::InitInfo transform{};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());

    const render::SpotLight spot{
        .intensity = 2.f,
        .attenuation = {.x = 1.f, .y = 2.f, .z = 3.f},
        .range = 10.f,
        .umbra = 0.6f,
        .penumbra = 1.2f,
        .light_set = 5,
        .enabled = true};
    game_entity::world().add(entity.value.get_id(), spot);

    graphics::light::rebuild();
    REQUIRE(graphics::light::cullable_light_count(5) == 1);

    TestLightBuffers buffers{};
    buffers.update(5);
    const std::vector<graphics::hlsl::LightParameters> parameters{buffers.cullable_parameters(1)};
    REQUIRE(parameters.size() == 1);
    CHECK(is_near(parameters[0].CosUmbra, std::cos(spot.umbra * 0.5f)));
    CHECK(is_near(parameters[0].CosPenumbra, std::cos(spot.penumbra * 0.5f)));
    CHECK(is_near(parameters[0].Range, spot.range));
    CHECK(is_near(parameters[0].Intensity, spot.intensity));
}

TEST_CASE("the culling's tiles and buffer sizes follow the tile size")
{
    constexpr u32 tile_size{graphics::hlsl::LightCullingTileSize};
    REQUIRE(tile_size == 32);

    // A surface the size of one tile is one tile; one pixel more is two.
    CHECK(graphics::light::tile_count(tile_size, tile_size).x == 1);
    CHECK(graphics::light::tile_count(tile_size, tile_size).y == 1);
    CHECK(graphics::light::tile_count(tile_size + 1, tile_size).x == 2);
    CHECK(graphics::light::tile_count(tile_size, tile_size + 1).y == 2);
    CHECK(graphics::light::tile_count(tile_size - 1, tile_size - 1).x == 1);

    // The renderer's surfaces: 800x600 is 25x19 tiles.
    const math::u32v2 tiles{graphics::light::tile_count(800, 600)};
    CHECK(tiles.x == 25);
    CHECK(tiles.y == 19);

    // The light grid holds a uint2 per tile, the index list MaxAverageLightsPerTile light indices per tile.
    CHECK(graphics::light::light_grid_bytes({1, 1}) == 8);
    CHECK(graphics::light::light_grid_bytes(tiles) == 8 * 25 * 19);
    CHECK(graphics::light::index_list_bytes({1, 1}) == 4 * graphics::hlsl::MaxAverageLightsPerTile);
    CHECK(graphics::light::index_list_bytes(tiles) == 4 * graphics::hlsl::MaxAverageLightsPerTile * 25 * 19);
}

TEST_SUITE_END();
