// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ECS/Ecs.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Readback.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Model/EditorContent.h"
#include "TestMeshes.h"
#include "TestSession.h"
#include "Utilities/Math.h"

#include <doctest.h>

#include <array>
#include <cmath>
#include <span>
#include <vector>

using namespace primal;

// A point light and a spot light over a floor, seen from straight above. A tile that the culling takes a light from
// by mistake stays dark, so every floor pixel well inside of a light's reach has to be lit.

namespace
{

constexpr u32 width{480};
constexpr u32 height{320};
constexpr f32 aspect_ratio{static_cast<f32>(width) / static_cast<f32>(height)};
constexpr f32 camera_height{20.f};

constexpr math::v3 lamp_position{.x = 4.f, .y = 1.f, .z = 2.5f};
constexpr f32 lamp_range{4.f};
constexpr math::v3 spot_position{.x = -4.f, .y = 6.f, .z = -2.f};
constexpr f32 spot_angle{0.9f};

struct Pictures
{
    std::vector<u8> lit;
    std::vector<u8> dark;
};

struct Misses
{
    u32 lit{0};    // floor pixels that a light reaches
    u32 missed{0}; // of these, the ones that are as dark as without the lights
};

auto take_picture(const graphics::Surface surface, const game_entity::EntityId camera) -> std::vector<u8>
{
    std::vector<u8> picture;
    REQUIRE(
        graphics::request_readback(
            surface.get_id(), [&](const graphics::ReadbackImage &image) { picture = graphics::to_rgba8_srgb(image); }));
    // Each frame in flight has light grids of its own, so the last picture is of a second round.
    for (u32 i{0}; i < graphics::frame_buffer_count + 1; ++i)
    {
        graphics_test::pump_events();
        graphics::scene::prepare();
        const graphics::SurfaceFrame frame{.surface = surface, .info = {.camera_entity = id::id_type{camera}}};
        graphics::render_frame({&frame, 1});
    }
    REQUIRE(picture.size() == size_t{width} * height * 4);
    return picture;
}

// `visible`: the floor's part in the picture, in meters.
auto count_misses(const Pictures &pictures, const math::v2 visible) -> Misses
{
    Misses result{};
    for (u32 y{0}; y < height; ++y)
    {
        for (u32 x{0}; x < width; ++x)
        {
            // The camera's right is -X and its up is +Z.
            const f32 floor_x{(0.5f - (static_cast<f32>(x) + 0.5f) / static_cast<f32>(width)) * visible.x};
            const f32 floor_z{(0.5f - (static_cast<f32>(y) + 0.5f) / static_cast<f32>(height)) * visible.y};
            const bool in_lamp{
                std::hypot(floor_x - lamp_position.x, floor_z - lamp_position.z, lamp_position.y) < 0.75f * lamp_range};
            const bool in_spot{
                std::hypot(floor_x - spot_position.x, floor_z - spot_position.z) <
                0.7f * spot_position.y * std::tan(spot_angle * 0.5f)};
            if (in_lamp || in_spot)
            {
                const size_t pixel{(size_t{y} * width + x) * 4};
                ++result.lit;
                result.missed += pictures.lit[pixel] <= pictures.dark[pixel] ? 1 : 0;
            }
        }
    }
    return result;
}

template <class T, class... Args>
auto spawn_part(const actor::Transform &transform, Args &&...args) -> T &
{
    actor::Actor *const spawned{actor::spawn({.transform = transform}).get()};
    REQUIRE(spawned != nullptr);
    T *const part{spawned->add_part<T>("Part", {}, nullptr, std::forward<Args>(args)...)};
    REQUIRE(part != nullptr);
    return *part;
}

auto run(const id::id_type cube, const id::id_type material, const graphics::Surface surface) -> void
{
    const math::v4 down{math::quat_from_euler(math::v3{.x = math::half_pi})};
    const std::array<id::id_type, 1> materials{material};
    spawn_part<actor::MeshPart>(
        {.position = {.y = -0.5f}, .scale = {.x = 60.f, .y = 1.f, .z = 60.f}},
        cube,
        std::span<const id::id_type>{materials});
    auto &lamp{spawn_part<actor::PointLightPart>(
        {.position = lamp_position}, render::PointLight{.intensity = 10.f, .range = lamp_range})};
    auto &spot{spawn_part<actor::SpotLightPart>(
        {.position = spot_position, .rotation = down},
        render::SpotLight{.intensity = 10.f, .range = 9.f, .umbra = 0.8f * spot_angle, .penumbra = spot_angle})};
    auto &camera{spawn_part<actor::CameraPart>(
        {.position = {.y = camera_height}, .rotation = down}, render::Camera{.aspect_ratio = aspect_ratio})};
    const game_entity::EntityId camera_entity{camera.entity().get_id()};

    const auto check{[&](const math::v2 visible)
                     {
                         Pictures pictures{.lit = take_picture(surface, camera_entity), .dark = {}};
                         lamp.set_enabled(false);
                         spot.set_enabled(false);
                         pictures.dark = take_picture(surface, camera_entity);
                         lamp.set_enabled(true);
                         spot.set_enabled(true);
                         const Misses misses{count_misses(pictures, visible)};
                         CHECK(misses.lit > 5000);
                         CHECK(misses.missed == 0);
                     }};

    // The same surface all the time: its light grid has to follow the camera.
    const auto check_perspective{[&](const f32 field_of_view)
                                 {
                                     CAPTURE(field_of_view);
                                     camera.set_projection(render::Projection::perspective);
                                     camera.set_field_of_view(field_of_view);
                                     const f32 visible{2.f * camera_height * std::tan(field_of_view * math::pi * 0.5f)};
                                     check({.x = visible * aspect_ratio, .y = visible});
                                 }};
    const auto check_orthographic{[&](const f32 view_width)
                                  {
                                      CAPTURE(view_width);
                                      camera.set_projection(render::Projection::orthographic);
                                      camera.set_view_size(view_width, view_width / aspect_ratio);
                                      check({.x = view_width, .y = view_width / aspect_ratio});
                                  }};
    check_perspective(0.25f);
    check_orthographic(24.f);
    check_orthographic(14.f);
    check_orthographic(40.f);
    check_perspective(0.25f);
    check_perspective(0.35f);
}

}

TEST_SUITE_BEGIN("light culling");

TEST_CASE("the light culling keeps every light that reaches a tile, for both projections")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    {
        editor::model::EditorContent editor_content{};
        REQUIRE(editor_content.load("shaders/EditorDefault.shaderpack", graphics_test::platform()).has_value());
        const graphics::Surface surface{graphics::create_offscreen_surface(width, height)};
        REQUIRE(surface.is_valid());

        const id::id_type cube{graphics_test::create_cube()};
        run(cube, editor_content.default_material(), surface);

        actor::destroy_all();
        graphics::scene::prepare();
        content::destroy_resource(cube, content::AssetType::mesh);
        editor_content.unload();
        graphics::remove_surface(surface.get_id());
    }
    session.shutdown_and_check();
}

TEST_SUITE_END();
