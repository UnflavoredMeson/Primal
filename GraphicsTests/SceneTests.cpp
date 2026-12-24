// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "Content/ContentToEngine.h"
#include "ECS/Ecs.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"
#include "GpuTestHelpers.h"
#include "Graphics/FrameTimings.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Readback.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "TestContent.h"
#include "TestSession.h"
#include "Utilities/Math.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <fstream>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

import primal.frame;

using namespace primal;

// A hand-made scene through the whole renderer: a camera entity on a view, a directional light, an entity with a
// render::MeshRenderer whose geometry and textures are made in memory and whose material comes from the TestShader
// shader pack. A test passes when the scene's stats name the render items and the validation layer reports nothing.

namespace
{

constexpr u64 first_light_set{0};
constexpr u64 second_light_set{1};
constexpr const char *test_shader_pack{"shaders/TestShader.shaderpack"};

// The order TestShader.hlsl reads a textured material's textures in.
struct TextureUsage
{
    enum Usage : u32
    {
        ambient_occlusion,
        base_color,
        emissive,
        metal_rough,
        normal,

        count
    };
};

auto read_file(const char *path, std::vector<u64> &blob, u64 &size) -> bool
{
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file)
    {
        return false;
    }
    const auto file_size{static_cast<u64>(file.tellg())};
    if (file_size == 0)
    {
        return false;
    }
    // 8-byte aligned, as the shader pack needs.
    blob.assign((file_size + sizeof(u64) - 1) / sizeof(u64), 0);
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(blob.data()), static_cast<std::streamsize>(file_size)))
    {
        return false;
    }
    size = file_size;
    return true;
}

class TestScene
{
  public:
    enum class Contents : u8
    {
        mesh_and_light,
        assets_only, // no entities: the test makes its own from geometry(), material() and ambient_light()
    };

    explicit TestScene(const Contents contents = Contents::mesh_and_light)
        : _contents{contents}
    {
        _loaded = load();
    }
    DISABLE_COPY_AND_MOVE(TestScene);

    ~TestScene()
    {
        release();
    }

    [[nodiscard]] auto is_loaded() const -> bool
    {
        return _loaded;
    }

    [[nodiscard]] auto mesh_entity() const -> game_entity::Entity
    {
        return _mesh_entity;
    }

    [[nodiscard]] auto geometry() const -> id::id_type
    {
        return _geometry_id;
    }

    [[nodiscard]] auto material() const -> id::id_type
    {
        return _material_id;
    }

    // With textures only for Contents::assets_only.
    [[nodiscard]] auto ambient_light() const -> render::AmbientLight
    {
        return {.diffuse_texture = _diffuse_id, .specular_texture = _specular_id, .brdf_lut_texture = _brdf_lut_id};
    }

  private:
    auto load() -> bool
    {
        std::vector<u64> blob;
        u64 size{0};
        if (!read_file(test_shader_pack, blob, size))
        {
            static_cast<void>(gpu_unavailable(
                "the TestShader shader pack (shaders/TestShader.shaderpack) is missing; the EngineShaders target makes "
                "it"));
            return false;
        }
        const std::span<const u8> bytes{reinterpret_cast<const u8 *>(blob.data()), static_cast<size_t>(size)};
        const auto result{content::add_shader_pack(bytes, graphics_test::platform(), _shader_pack_groups)};
        if (!result)
        {
            static_cast<void>(
                gpu_unavailable("the TestShader shader pack could not be read for the graphics backend under test"));
            return false;
        }

        const auto find_group = [this](const std::string_view name) -> id::id_type
        {
            const auto group{std::ranges::find(_shader_pack_groups, name, &content::ShaderPackGroup::name)};
            return group == _shader_pack_groups.end() ? id::invalid_id : group->id;
        };
        const id::id_type vertex_shader{find_group("TestShaderVS")};
        const id::id_type pixel_shader{find_group("TestShaderPSTextured")};
        if (!id::is_valid(vertex_shader) || !id::is_valid(pixel_shader))
        {
            static_cast<void>(
                gpu_unavailable("the TestShader shader pack has no TestShaderVS or TestShaderPSTextured group"));
            return false;
        }

        if (!create_textures() || !create_material(vertex_shader, pixel_shader) || !create_geometry() ||
            !(_contents == Contents::assets_only ? create_environment() : create_entities()))
        {
            return false;
        }
        return true;
    }

    auto set_usage(std::vector<u8> &blob) -> bool
    {
        const id::id_type id{content::create_resource(blob.data(), content::AssetType::texture)};
        if (!id::is_valid(id))
        {
            static_cast<void>(gpu_unavailable("a test texture could not be made on this device"));
            return false;
        }
        _texture_ids.push_back(id);
        return true;
    }

    auto create_textures() -> bool
    {
        using graphics_test::make_checkerboard_texture;
        std::array<std::vector<u8>, TextureUsage::count> blobs{};
        blobs[TextureUsage::ambient_occlusion] = make_checkerboard_texture(4, false, 0xffff'ffff, 0xffc0'c0c0);
        blobs[TextureUsage::base_color] = make_checkerboard_texture(16, true, 0xff20'60e0, 0xffe0'e0e0);
        blobs[TextureUsage::emissive] = make_checkerboard_texture(8, true, 0xff00'0000, 0xff10'2040);
        // Red is the metallic value, green the roughness.
        blobs[TextureUsage::metal_rough] = make_checkerboard_texture(8, false, 0xff00'40ff, 0xff00'c000);
        // (0.5, 0.5, 1): straight up in tangent space.
        blobs[TextureUsage::normal] = make_checkerboard_texture(4, false, 0xffff'8080, 0xffff'8080);
        for (std::vector<u8> &blob : blobs)
        {
            if (!set_usage(blob))
            {
                return false;
            }
        }
        return true;
    }

    auto create_material(const id::id_type vertex_shader, const id::id_type pixel_shader) -> bool
    {
        graphics::MaterialInitInfo info{};
        info.type = graphics::MaterialType::opaque;
        info.shader_ids[std::to_underlying(graphics::ShaderType::vertex)] = vertex_shader;
        info.shader_ids[std::to_underlying(graphics::ShaderType::pixel)] = pixel_shader;
        info.texture_count = static_cast<u32>(_texture_ids.size());
        info.texture_ids = _texture_ids.data();
        _material_id = content::create_resource(&info, content::AssetType::material);
        if (!id::is_valid(_material_id))
        {
            _material_id = id::invalid_id;
            static_cast<void>(gpu_unavailable("the test material could not be made on this device"));
            return false;
        }
        return true;
    }

    auto create_geometry() -> bool
    {
        using graphics_test::ElementsType;
        using graphics_test::Lod;
        using graphics_test::make_box;
        using graphics_test::make_geometry;

        Lod lod{};
        lod.submeshes.push_back(make_box(ElementsType::static_normal_texture, {.x = 0.7f, .y = 0.7f, .z = 0.7f}));
        const std::span<const Lod> lods{&lod, 1};
        const std::vector<u8> blob{make_geometry(lods)};
        _geometry_id = content::create_resource(blob.data(), content::AssetType::mesh);
        if (!id::is_valid(_geometry_id))
        {
            _geometry_id = id::invalid_id;
            static_cast<void>(gpu_unavailable("the test geometry could not be made on this device"));
            return false;
        }
        return true;
    }

    // The pictures only have to be the same in every run, so the lookup table is just some texture.
    auto create_environment() -> bool
    {
        using graphics_test::make_cube_map;
        std::vector<u8> diffuse{make_cube_map(4, 1, {.x = 0.3f, .y = 0.35f, .z = 0.5f})};
        std::vector<u8> specular{make_cube_map(16, 5, {.x = 0.6f, .y = 0.6f, .z = 0.7f})};
        std::vector<u8> brdf_lut{graphics_test::make_checkerboard_texture(4, false, 0xff00'20e0, 0xff00'20e0)};
        for (auto [blob, texture] :
             {std::pair{&diffuse, &_diffuse_id}, {&specular, &_specular_id}, {&brdf_lut, &_brdf_lut_id}})
        {
            if (!set_usage(*blob))
            {
                return false;
            }
            *texture = _texture_ids.back();
        }
        return true;
    }

    auto create_entities() -> bool
    {
        _mesh_entity = graphics_test::create_entity({.x = 0.f, .y = 0.f, .z = 0.f});
        if (!_mesh_entity.is_valid())
        {
            return false;
        }
        game_entity::world().add(
            ecs::entity_id{_mesh_entity.get_id()},
            render::MeshRenderer{.geometry = _geometry_id, .materials = {_material_id}, .material_count = 1});

        _light_entity = graphics_test::create_entity({}, {.x = 0.9f, .y = 0.4f, .z = 0.f});
        if (!_light_entity.is_valid())
        {
            return false;
        }
        game_entity::world().add(
            ecs::entity_id{_light_entity.get_id()}, render::DirectionalLight{.light_set = first_light_set});
        return true;
    }

    auto release() -> void
    {
        bool entities_removed{false};
        if (_mesh_entity.is_valid() && game_entity::is_alive(_mesh_entity.get_id()))
        {
            game_entity::remove(_mesh_entity.get_id());
            entities_removed = true;
        }
        if (_light_entity.is_valid() && game_entity::is_alive(_light_entity.get_id()))
        {
            game_entity::remove(_light_entity.get_id());
            entities_removed = true;
        }
        _mesh_entity = {};
        _light_entity = {};
        if (entities_removed)
        {
            // The render items go before the content they draw.
            graphics::scene::prepare();
        }
        if (id::is_valid(_geometry_id))
        {
            content::destroy_resource(_geometry_id, content::AssetType::mesh);
            _geometry_id = id::invalid_id;
        }
        if (id::is_valid(_material_id))
        {
            content::destroy_resource(_material_id, content::AssetType::material);
            _material_id = id::invalid_id;
        }
        for (id::id_type &texture_id : _texture_ids)
        {
            if (id::is_valid(texture_id))
            {
                content::destroy_resource(texture_id, content::AssetType::texture);
                texture_id = id::invalid_id;
            }
        }
        _texture_ids.clear();
        for (const content::ShaderPackGroup &group : _shader_pack_groups)
        {
            if (id::is_valid(group.id))
            {
                content::remove_shader_group(group.id);
            }
        }
        _shader_pack_groups.clear();
    }

    Contents _contents;
    bool _loaded{false};
    std::vector<content::ShaderPackGroup> _shader_pack_groups;
    std::vector<id::id_type> _texture_ids;
    id::id_type _material_id{id::invalid_id};
    id::id_type _geometry_id{id::invalid_id};
    id::id_type _diffuse_id{id::invalid_id};
    id::id_type _specular_id{id::invalid_id};
    id::id_type _brdf_lut_id{id::invalid_id};
    game_entity::Entity _mesh_entity{};
    game_entity::Entity _light_entity{};
};

struct Place
{
    math::v3 position{};
    math::v3 rotation{}; // pitch, yaw and roll in radians
};

// One of everything the engine's parts can make, in the order it is made.
struct SceneContents
{
    Place camera_place{.position = {.x = 0.f, .y = 3.f, .z = -10.f}, .rotation = {.x = 0.25f}};
    render::Camera camera{.aspect_ratio = 1.5f};
    std::vector<Place> meshes{
        {.position = {.x = -1.5f}, .rotation = {.y = 0.4f}},
        {.position = {.x = 1.5f, .y = 0.3f, .z = -1.f}}};
    render::AmbientLight ambient{};
    Place sun_place{.rotation = {.x = 0.9f, .y = 0.4f}};
    render::DirectionalLight sun{.color = {.x = 1.f, .y = 0.9f, .z = 0.7f}, .intensity = 0.6f};
    Place lamp_place{.position = {.x = 0.f, .y = 1.f, .z = -1.5f}};
    render::PointLight lamp{.color = {.x = 0.2f, .y = 0.6f, .z = 1.f}, .intensity = 3.f, .range = 5.f};
    Place spot_place{.position = {.x = 1.5f, .y = 4.f, .z = -1.f}, .rotation = {.x = math::half_pi}};
    render::SpotLight spot{
        .color = {.x = 1.f, .y = 0.3f, .z = 0.2f},
        .intensity = 6.f,
        .range = 8.f,
        .umbra = 0.3f,
        .penumbra = 0.7f};
};

template <class C>
auto create_plain(const Place &place, const C &component) -> game_entity::EntityId
{
    const game_entity::EntityId entity{graphics_test::create_entity(place.position, place.rotation).get_id()};
    game_entity::world().add(entity, component);
    return entity;
}

template <class T, class... Args>
auto spawn_part(const Place &place, Args &&...args) -> T *
{
    actor::Actor *const spawned{
        actor::spawn({.transform = {.position = place.position, .rotation = math::quat_from_euler(place.rotation)}})
            .get()};
    REQUIRE(spawned != nullptr);
    T *const part{spawned->add_part<T>("Part", {}, nullptr, std::forward<Args>(args)...)};
    REQUIRE(part != nullptr);
    return part;
}

// The scene as the camera sees it, RGBA8.
auto take_picture(const graphics::Surface surface, const game_entity::EntityId camera) -> std::vector<u8>
{
    std::vector<u8> picture;
    REQUIRE(
        graphics::request_readback(
            surface.get_id(), [&](const graphics::ReadbackImage &image) { picture = graphics::to_rgba8_srgb(image); }));
    for (u32 i{0}; i < graphics::frame_buffer_count + 1; ++i)
    {
        graphics_test::pump_events();
        graphics::scene::prepare();
        const graphics::SurfaceFrame frame{
            .surface = surface, .info = {.light_set_key = first_light_set, .camera_entity = id::id_type{camera}}};
        graphics::render_frame({&frame, 1});
    }
    return picture;
}

auto count_differences(const std::vector<u8> &a, const std::vector<u8> &b) -> u32
{
    REQUIRE(a.size() == b.size());
    u32 count{0};
    for (size_t i{0}; i < a.size(); ++i)
    {
        count += a[i] != b[i] ? 1 : 0;
    }
    return count;
}

auto render_scene(const render::Projection projection) -> void
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const graphics_test::View &view{session.add_view("Scene", 480, 320, true)};
    if (!session.is_running())
    {
        return;
    }

    {
        const TestScene scene{};
        if (!scene.is_loaded())
        {
            return;
        }

        if (projection == render::Projection::orthographic)
        {
            render::Camera *const camera{
                game_entity::world().write<render::Camera>(ecs::entity_id{view.camera_entity.get_id()})};
            REQUIRE(camera != nullptr);
            camera->projection = render::Projection::orthographic;
            camera->view_width = 10.f;
            const u32 width{view.window.width()};
            const u32 height{view.window.height()};
            camera->view_height = width != 0 && height != 0
                                      ? camera->view_width * static_cast<f32>(height) / static_cast<f32>(width)
                                      : 10.f;
        }

        graphics_test::pump_events();
        graphics::scene::prepare();
        const graphics::scene::Stats stats{graphics::scene::stats()};
        CHECK_MESSAGE(stats.render_items == 1, "the mesh entity should make one render item");
        CHECK_MESSAGE(stats.visible_render_items == 1, "the mesh entity should be visible to the camera");
        CHECK_MESSAGE(stats.lights == 1, "the directional light should be in the light set");
        CHECK_MESSAGE(stats.light_sets == 1, "the directional light should make one light set");
        CHECK_MESSAGE(
            id::is_valid(graphics::scene::render_item_of(ecs::entity_id{scene.mesh_entity().get_id()})),
            "the scene should name the mesh entity's render item");

        const graphics::SurfaceFrame frame{
            .surface = view.surface,
            .info = {.light_set_key = first_light_set, .camera_entity = id::id_type{view.camera_entity.get_id()}}};
        graphics::render_frame(std::span<const graphics::SurfaceFrame>{&frame, 1});
    }

    session.shutdown_and_check();
}

struct BenchmarkCase
{
    std::string_view name;
    u32 view_count;
    u32 mesh_count;
};

[[nodiscard]] auto median(std::vector<f32> samples) -> f32
{
    const auto middle{samples.begin() + static_cast<std::ptrdiff_t>(samples.size() / 2)};
    std::ranges::nth_element(samples, middle);
    return *middle;
}

// Renders 'mesh_count' copies of the test mesh on every view and prints the medians of the frame's phases. With a frame
// interval the frames start that far apart, as with vsync, so the workers sleep between them.
auto benchmark_scene(const BenchmarkCase &benchmark, const std::chrono::microseconds frame_interval) -> void
{
    graphics_test::Session session{};
    for (u32 i{0}; i < benchmark.view_count && session.is_running(); ++i)
    {
        session.add_view("Benchmark", 320, 200, true);
    }
    if (!session.is_running())
    {
        return;
    }

    {
        const TestScene scene{};
        if (!scene.is_loaded())
        {
            return;
        }
        const auto *const renderer{
            game_entity::world().get<render::MeshRenderer>(ecs::entity_id{scene.mesh_entity().get_id()})};
        REQUIRE(renderer != nullptr);
        const render::MeshRenderer mesh{*renderer};

        constexpr u32 meshes_per_row{64};
        std::vector<game_entity::Entity> meshes;
        meshes.reserve(benchmark.mesh_count);
        for (u32 i{0}; i < benchmark.mesh_count; ++i)
        {
            const f32 x{static_cast<f32>(i % meshes_per_row) * 0.06f - 2.f};
            const u32 row{i / meshes_per_row};
            const f32 z{static_cast<f32>(row) * 0.06f};
            meshes.push_back(graphics_test::create_entity({.x = x, .y = 0.f, .z = z}));
            game_entity::world().add(ecs::entity_id{meshes.back().get_id()}, render::MeshRenderer{mesh});
        }

        std::vector<graphics::SurfaceFrame> frames;
        for (u32 i{0}; i < benchmark.view_count; ++i)
        {
            const graphics_test::View &view{session.view(i)};
            frames.push_back(
                {.surface = view.surface,
                 .info = {
                     .light_set_key = first_light_set, .camera_entity = id::id_type{view.camera_entity.get_id()}}});
        }

        constexpr u32 warm_up_frames{30};
        constexpr u32 sampled_frames{300};
        std::vector<f32> collect;
        std::vector<f32> job_pass;
        std::vector<f32> total;
        u32 render_items{0};
        auto next_frame{std::chrono::steady_clock::now()};
        for (u32 i{0}; i < warm_up_frames + sampled_frames; ++i)
        {
            next_frame += frame_interval;
            std::this_thread::sleep_until(next_frame);
            graphics_test::pump_events();
            graphics::scene::prepare();
            graphics::render_frame(frames);
            const graphics::FrameTimings timings{graphics::frame_timings()};
            if (i >= warm_up_frames)
            {
                collect.push_back(timings.collect_ms);
                job_pass.push_back(timings.jobs_ms);
                total.push_back(timings.total_ms);
                render_items = timings.render_items;
            }
        }
        MESSAGE(
            benchmark.name << ", " << frame_interval.count() << " us apart, " << render_items << " items: collect "
                           << median(collect) << " ms, job pass " << median(job_pass) << " ms, frame " << median(total)
                           << " ms");

        for (const game_entity::Entity entity : meshes)
        {
            game_entity::remove(entity.get_id());
        }
    }

    session.shutdown_and_check();
}

}

TEST_SUITE_BEGIN("graphics scene");

TEST_CASE("a hand-made scene renders through the whole renderer")
{
    render_scene(render::Projection::perspective);
}

TEST_CASE("the scene renders with an orthographic camera")
{
    render_scene(render::Projection::orthographic);
}

TEST_CASE("actors give the same picture as plain entities")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    {
        const TestScene scene{TestScene::Contents::assets_only};
        if (!scene.is_loaded())
        {
            return;
        }
        constexpr u32 width{240};
        constexpr u32 height{160};
        const graphics::Surface surface{graphics::create_offscreen_surface(width, height)};
        REQUIRE(surface.is_valid());
        const std::array<id::id_type, 1> materials{scene.material()};
        const SceneContents contents{.ambient = scene.ambient_light()};

        std::vector<game_entity::EntityId> entities{create_plain(contents.camera_place, contents.camera)};
        for (const Place &place : contents.meshes)
        {
            entities.push_back(create_plain(
                place,
                render::MeshRenderer{
                    .geometry = scene.geometry(), .materials = {scene.material()}, .material_count = 1}));
        }
        entities.push_back(create_plain({}, contents.ambient));
        entities.push_back(create_plain(contents.sun_place, contents.sun));
        entities.push_back(create_plain(contents.lamp_place, contents.lamp));
        entities.push_back(create_plain(contents.spot_place, contents.spot));
        const std::vector<u8> expected{take_picture(surface, entities.front())};
        const graphics::scene::Stats expected_stats{graphics::scene::stats()};
        for (const game_entity::EntityId entity : entities)
        {
            game_entity::remove(entity);
        }

        const actor::CameraPart *const camera{spawn_part<actor::CameraPart>(contents.camera_place, contents.camera)};
        for (const Place &place : contents.meshes)
        {
            spawn_part<actor::MeshPart>(place, scene.geometry(), std::span<const id::id_type>{materials});
        }
        const actor::AmbientLightPart *const sky{spawn_part<actor::AmbientLightPart>({}, contents.ambient)};
        const actor::DirectionalLightPart *const sun{
            spawn_part<actor::DirectionalLightPart>(contents.sun_place, contents.sun)};
        const actor::PointLightPart *const lamp{spawn_part<actor::PointLightPart>(contents.lamp_place, contents.lamp)};
        const actor::SpotLightPart *const spot{spawn_part<actor::SpotLightPart>(contents.spot_place, contents.spot)};
        const game_entity::EntityId camera_entity{camera->entity().get_id()};
        const std::vector<u8> picture{take_picture(surface, camera_entity)};

        REQUIRE(picture.size() == size_t{width} * height * 4);
        CHECK(count_differences(picture, expected) == 0);
        const graphics::scene::Stats stats{graphics::scene::stats()};
        CHECK(stats.visible_render_items == 2);
        CHECK(stats.lights == 4);
        CHECK(stats.lights == expected_stats.lights);
        CHECK(stats.visible_render_items == expected_stats.visible_render_items);

        // Every light shows, or the comparison above would say little.
        const auto changes_picture = [&](const auto &light)
        {
            light.set_enabled(false);
            const u32 differences{count_differences(take_picture(surface, camera_entity), expected)};
            light.set_enabled(true);
            return differences > 100;
        };
        CHECK(changes_picture(*sky));
        CHECK(changes_picture(*sun));
        CHECK(changes_picture(*lamp));
        CHECK(changes_picture(*spot));
        CHECK(count_differences(take_picture(surface, camera_entity), expected) == 0);

        actor::destroy_all();
        graphics::scene::prepare();
        graphics::remove_surface(surface.get_id());
    }
    session.shutdown_and_check();
}

TEST_CASE("the renderer follows changes of actors")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    const std::array views{
        session.add_view("Actors 1", 480, 320, false), session.add_view("Actors 2", 320, 400, false)};
    if (!session.is_running())
    {
        return;
    }
    {
        const TestScene scene{TestScene::Contents::assets_only};
        if (!scene.is_loaded())
        {
            return;
        }
        const std::array<id::id_type, 1> materials{scene.material()};
        const SceneContents contents{};
        const std::array cameras{
            spawn_part<actor::CameraPart>(contents.camera_place, contents.camera),
            spawn_part<actor::CameraPart>(contents.camera_place, contents.camera)};

        // One actor with the level's parts, and lamps that are actors of their own.
        actor::Actor *const level{actor::spawn({.name = "Level"}).get()};
        REQUIRE(level != nullptr);
        actor::MeshPart *const first{level->add_part<actor::MeshPart>(
            "First", {.position = {.x = -1.5f}}, nullptr, scene.geometry(), std::span<const id::id_type>{materials})};
        actor::MeshPart *const second{level->add_part<actor::MeshPart>(
            "Second", {.position = {.x = 1.5f}}, nullptr, scene.geometry(), std::span<const id::id_type>{materials})};
        REQUIRE(first != nullptr);
        REQUIRE(second != nullptr);
        for (const u64 light_set : {first_light_set, second_light_set})
        {
            render::AmbientLight sky{scene.ambient_light()};
            sky.light_set = light_set;
            level->add_part<actor::AmbientLightPart>(light_set == 0 ? "Sky 1" : "Sky 2", {}, nullptr, sky);
            level->add_part<actor::DirectionalLightPart>(
                light_set == 0 ? "Sun 1" : "Sun 2",
                {.rotation = math::quat_from_euler(contents.sun_place.rotation)},
                nullptr,
                render::DirectionalLight{.light_set = light_set});
        }
        std::vector<actor::PointLightPart *> lamps;
        for (s32 x{-2}; x <= 2; ++x)
        {
            lamps.push_back(
                spawn_part<actor::PointLightPart>(
                    Place{.position = {.x = static_cast<f32>(x), .y = 1.f, .z = -1.5f}}, contents.lamp));
        }

        const auto render_frames = [&](const u32 count)
        {
            for (u32 i{0}; i < count; ++i)
            {
                graphics_test::pump_events();
                frame::run(
                    1.f / 60.f,
                    [&]
                    {
                        graphics::scene::prepare();
                        std::array<graphics::SurfaceFrame, 2> frames{};
                        for (u32 v{0}; v < frames.size(); ++v)
                        {
                            frames[v].surface = views[v].surface;
                            frames[v].info.light_set_key = v == 0 ? first_light_set : second_light_set;
                            frames[v].info.camera_entity = id::id_type{cameras[v]->entity().get_id()};
                        }
                        graphics::render_frame(frames);
                    });
            }
        };

        constexpr u32 frame_count{4};
        render_frames(frame_count);
        graphics::scene::Stats stats{graphics::scene::stats()};
        CHECK(stats.render_items == 2);
        CHECK(stats.visible_render_items == 2);
        CHECK(stats.lights == 9);
        CHECK(stats.light_sets == 2);

        first->set_visible(false);
        second->set_position({.x = 1.f, .y = 1.f, .z = 0.f});
        lamps[0]->set_light_set(second_light_set);
        lamps[1]->set_range(6.f);
        lamps[2]->set_enabled(false);
        cameras[0]->set_field_of_view(0.4f);
        cameras[1]->set_projection(render::Projection::orthographic);
        cameras[1]->set_view_size(12.f, 15.f);
        render_frames(frame_count);
        stats = graphics::scene::stats();
        CHECK(stats.render_items == 2);
        CHECK(stats.visible_render_items == 1);
        CHECK(stats.lights == 8);

        // Its place in the list may be given to the new actor's mesh in the same frame.
        level->remove_part(*first);
        lamps.back()->owner().destroy();
        spawn_part<actor::MeshPart>(
            {.position = {.x = -2.f}}, scene.geometry(), std::span<const id::id_type>{materials});
        lamps[2]->set_enabled(true);
        render_frames(frame_count);
        stats = graphics::scene::stats();
        CHECK(stats.render_items == 2);
        CHECK(stats.visible_render_items == 2);
        CHECK(stats.lights == 8);

        // The render items go before the content they draw.
        actor::destroy_all();
        graphics::scene::prepare();
        stats = graphics::scene::stats();
        CHECK(stats.render_items == 0);
        CHECK(stats.lights == 0);
    }
    session.shutdown_and_check();
}

TEST_CASE("benchmark: the renderer's job pass" * doctest::skip())
{
    constexpr std::array cases{
        BenchmarkCase{.name = "one view, small", .view_count = 1, .mesh_count = 1'024},
        BenchmarkCase{.name = "one view, large", .view_count = 1, .mesh_count = 8'192},
        BenchmarkCase{.name = "four views", .view_count = 4, .mesh_count = 1'024},
    };
    for (const BenchmarkCase &benchmark : cases)
    {
        benchmark_scene(benchmark, std::chrono::microseconds{0});
        benchmark_scene(benchmark, std::chrono::microseconds{8'333});
    }
}

TEST_SUITE_END();
