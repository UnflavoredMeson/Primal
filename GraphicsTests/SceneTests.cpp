// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "Content/ContentToEngine.h"
#include "ECS/Ecs.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "GpuTestHelpers.h"
#include "Graphics/FrameTimings.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "TestContent.h"
#include "TestSession.h"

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

using namespace primal;

// A hand-made scene through the whole renderer: a camera entity on a view, a directional light, an entity with a
// render::MeshRenderer whose geometry and textures are made in memory and whose material comes from the TestShader
// shader pack. A test passes when the scene's stats name the render items and the validation layer reports nothing.

namespace
{

constexpr u64 first_light_set{0};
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
    TestScene()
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
            !create_entities())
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

    bool _loaded{false};
    std::vector<content::ShaderPackGroup> _shader_pack_groups;
    std::vector<id::id_type> _texture_ids;
    id::id_type _material_id{id::invalid_id};
    id::id_type _geometry_id{id::invalid_id};
    game_entity::Entity _mesh_entity{};
    game_entity::Entity _light_entity{};
};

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
