// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../ContentTools/Geometry.h"
#include "CommonHeaders.h"
#include "Components/Entity.h"
#include "Components/Geometry.h"
#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "Graphics/Renderer.h"
#include "Platform/Platform.h"
#include "Scripts.h"
#include "Test.h"
#include "Utilities/Math.h"
#include "Utilities/Utilities.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#if TEST_RENDERER

using namespace primal;

auto create_one_game_entity(const math::v3 position, const math::v3 rotation, geometry::InitInfo *const geometry_info)
    -> game_entity::Entity;
auto remove_game_entity(const game_entity::EntityId id) -> void;
auto read_file(const std::filesystem::path &path, std::unique_ptr<u8[]> &data, u64 &size) -> bool;

namespace
{

id::id_type fan_model_id{id::invalid_id};
id::id_type int_model_id{id::invalid_id};
id::id_type lab_model_id{id::invalid_id};
id::id_type fembot_model_id{id::invalid_id};
id::id_type sphere_model_id{id::invalid_id};

game_entity::EntityId fan_entity_id{id::invalid_id};
game_entity::EntityId int_entity_id{id::invalid_id};
game_entity::EntityId lab_entity_id{id::invalid_id};
game_entity::EntityId fembot_entity_id{id::invalid_id};
game_entity::EntityId sphere_entity_ids[12];

enum class TextureUsage : u32
{
    ambient_occlusion = 0,
    base_color,
    emissive,
    metal_rough,
    normal,

    count
};

id::id_type texture_ids[std::to_underlying(TextureUsage::count)];

id::id_type ibl_brdf_lut_id{id::invalid_id};
id::id_type ibl_diffuse_id{id::invalid_id};
id::id_type ibl_specular_id{id::invalid_id};

id::id_type vs_id{id::invalid_id};
id::id_type ps_id{id::invalid_id};
id::id_type textured_ps_id{id::invalid_id};
std::vector<content::ShaderPackGroup> shader_pack_groups;
id::id_type default_mtl_id{id::invalid_id};
id::id_type fembot_mtl_id{id::invalid_id};

id::id_type pbr_mtl_ids[12];

graphics::Light ibl_light{};

[[nodiscard]] auto load_asset(const std::filesystem::path &path, const content::AssetType type) -> id::id_type
{
    std::unique_ptr<u8[]> buffer;
    u64 size{0};
    if (!read_file(path, buffer, size))
    {
        log::error(log::Category::test, "Could not read EngineTest asset '{}'.", path.generic_string());
        return id::invalid_id;
    }

    const id::id_type asset_id{content::create_resource(buffer.get(), type)};
    assert(id::is_valid(asset_id));
    return asset_id;
}

[[nodiscard]] auto load_model(const std::filesystem::path &path) -> id::id_type
{
    // load test model
    return load_asset(path, content::AssetType::mesh);
}

[[nodiscard]] auto load_texture(const std::filesystem::path &path) -> id::id_type
{
    // load test texture
    return load_asset(path, content::AssetType::texture);
}

auto load_shaders() -> bool
{
    constexpr std::string_view pack_path{"shaders/TestShader.shaderpack"};
    log::info(log::Category::test, "Loading shader pack {}", pack_path);
    std::unique_ptr<u8[]> pack_data;
    u64 pack_size{0};
    if (!read_file(pack_path, pack_data, pack_size))
    {
        log::error(log::Category::test, "Missing shader pack {}", pack_path);
        return false;
    }

    std::vector<u64> aligned_pack((pack_size + sizeof(u64) - 1) / sizeof(u64));
    std::memcpy(aligned_pack.data(), pack_data.get(), static_cast<std::size_t>(pack_size));
    std::vector<content::ShaderPackGroup> groups;
    const auto loaded{content::add_shader_pack(
        {reinterpret_cast<const u8 *>(aligned_pack.data()), static_cast<std::size_t>(pack_size)},
        graphics::GraphicsPlatform::direct3d12,
        groups)};
    if (!loaded)
    {
        log::error(log::Category::test, "Failed to load shader pack {}", pack_path);
        return false;
    }

    shader_pack_groups = std::move(groups);
    const auto find_group = [](const std::string_view name) -> id::id_type
    {
        const auto group{std::ranges::find(shader_pack_groups, name, &content::ShaderPackGroup::name)};
        if (group == shader_pack_groups.end())
        {
            log::error(log::Category::test, "Shader pack is missing group {}", name);
            return id::invalid_id;
        }
        return group->id;
    };

    vs_id = find_group("TestShaderVS");
    ps_id = find_group("TestShaderPS");
    textured_ps_id = find_group("TestShaderPSTextured");
    if (!id::is_valid(vs_id) || !id::is_valid(ps_id) || !id::is_valid(textured_ps_id))
    {
        for (const content::ShaderPackGroup &group : shader_pack_groups)
        {
            content::remove_shader_group(group.id);
        }
        shader_pack_groups.clear();
        vs_id = ps_id = textured_ps_id = id::invalid_id;
        return false;
    }
    log::info(log::Category::test, "Loaded shader pack {} with {} groups", pack_path, shader_pack_groups.size());
    return true;
}

auto create_material() -> void
{
    assert(id::is_valid(vs_id) && id::is_valid(ps_id) && id::is_valid(textured_ps_id));
    graphics::MaterialInitInfo info{};
    info.shader_ids[graphics::ShaderType::vertex] = vs_id;
    info.shader_ids[graphics::ShaderType::pixel] = ps_id;
    info.type = graphics::MaterialType::opaque;
    default_mtl_id = content::create_resource(&info, content::AssetType::material);

    constexpr math::v2 metal_rough[_countof(pbr_mtl_ids)]{
        {.x = 0.f, .y = 0.0f},
        {.x = 0.f, .y = 0.2f},
        {.x = 0.f, .y = 0.4f},
        {.x = 0.f, .y = 0.6f},
        {.x = 0.f, .y = 0.8f},
        {.x = 0.f, .y = 1.f},
        {.x = 1.f, .y = 0.0f},
        {.x = 1.f, .y = 0.2f},
        {.x = 1.f, .y = 0.4f},
        {.x = 1.f, .y = 0.6f},
        {.x = 1.f, .y = 0.8f},
        {.x = 1.f, .y = 1.f},
    };
    graphics::MaterialSurface &s{info.surface};
    s.base_color[0] = s.base_color[1] = s.base_color[2] = 172;
    s.base_color[3] = 255;
    s.emissive[0] = 255;
    s.emissive[1] = 172;
    s.emissive[2] = 0;
    s.emissive_intensity = static_cast<u16>(0.f * (65535.f / 10000.f));

    for (u32 i{0}; i < _countof(pbr_mtl_ids); ++i)
    {
        s.metallic = static_cast<u8>(255 * metal_rough[i].x);
        s.roughness = static_cast<u8>(255 * metal_rough[i].y);
        pbr_mtl_ids[i] = content::create_resource(&info, content::AssetType::material);
    }

    info.shader_ids[graphics::ShaderType::pixel] = textured_ps_id;
    info.texture_count = std::to_underlying(TextureUsage::count);
    info.texture_ids = &texture_ids[0];
    fembot_mtl_id = content::create_resource(&info, content::AssetType::material);
}

auto create_ibl_light() -> void
{
    graphics::LightInitInfo info{};
    info.entity_id = 0;
    info.type = graphics::Light::Type::ambient;
    info.ambient_params.brdf_lut_texture_id = ibl_brdf_lut_id;
    info.ambient_params.diffuse_texture_id = ibl_diffuse_id;
    info.ambient_params.specular_texture_id = ibl_specular_id;

    ibl_light = graphics::create_light(info);
}

auto remove_model(const id::id_type model_id) -> void
{
    if (id::is_valid(model_id))
    {
        content::destroy_resource(model_id, content::AssetType::mesh);
    }
}
}

auto get_shader_pack_groups() -> std::span<const content::ShaderPackGroup>
{
    return shader_pack_groups;
}

auto create_render_items() -> bool
{
    const std::filesystem::path asset_directory{platform::executable_directory() / "assets"};
    constexpr std::string_view required_assets[]{
        "lab_model.model",
        "fan_model.model",
        "int_model.model",
        "fembot_model.model",
        "sphere_model.model",
        "ambient_occlusion.texture",
        "base_color.texture",
        "emissive.texture",
        "metal_rough.texture",
        "normal.texture",
        "ibl/brdf_lut.texture",
        "ibl/set4/diffuse.texture",
        "ibl/set4/specular.texture"};
    bool missing_assets{};
    for (const std::string_view asset : required_assets)
    {
        const std::filesystem::path path{asset_directory / asset};
        std::error_code error{};
        if (!std::filesystem::exists(path, error) || error)
        {
            log::error(
                log::Category::test,
                "Missing EngineTest asset '{}'. Build with PRIMAL_TEST_ASSET_SOURCES set to import local assets, or "
                "unset to download the finished-asset archive.",
                path.generic_string());
            missing_assets = true;
        }
    }
    if (missing_assets)
    {
        return false;
    }

    std::memset(&texture_ids[0], 0xff, sizeof(id::id_type) * _countof(texture_ids));
    std::memset(pbr_mtl_ids, 0xff, sizeof(pbr_mtl_ids));
    bool shaders_loaded{false};

    std::thread threads[]{
        std::thread{[&asset_directory]
                    {
                        texture_ids[std::to_underlying(TextureUsage::ambient_occlusion)] =
                            load_texture(asset_directory / "ambient_occlusion.texture");
                    }},
        std::thread{[&asset_directory]
                    {
                        texture_ids[std::to_underlying(TextureUsage::base_color)] =
                            load_texture(asset_directory / "base_color.texture");
                    }},
        std::thread{[&asset_directory]
                    {
                        texture_ids[std::to_underlying(TextureUsage::emissive)] =
                            load_texture(asset_directory / "emissive.texture");
                    }},
        std::thread{[&asset_directory]
                    {
                        texture_ids[std::to_underlying(TextureUsage::metal_rough)] =
                            load_texture(asset_directory / "metal_rough.texture");
                    }},
        std::thread{[&asset_directory]
                    {
                        texture_ids[std::to_underlying(TextureUsage::normal)] =
                            load_texture(asset_directory / "normal.texture");
                    }},

        std::thread{[&asset_directory] { ibl_brdf_lut_id = load_texture(asset_directory / "ibl/brdf_lut.texture"); }},

        std::thread{[&asset_directory]
                    { ibl_diffuse_id = load_texture(asset_directory / "ibl/set4/diffuse.texture"); }},
        std::thread{[&asset_directory]
                    { ibl_specular_id = load_texture(asset_directory / "ibl/set4/specular.texture"); }},

        std::thread{[&asset_directory] { lab_model_id = load_model(asset_directory / "lab_model.model"); }},
        std::thread{[&asset_directory] { fan_model_id = load_model(asset_directory / "fan_model.model"); }},
        std::thread{[&asset_directory] { int_model_id = load_model(asset_directory / "int_model.model"); }},
        std::thread{[&asset_directory] { fembot_model_id = load_model(asset_directory / "fembot_model.model"); }},
        std::thread{[&asset_directory] { sphere_model_id = load_model(asset_directory / "sphere_model.model"); }},
        std::thread{[&shaders_loaded] { shaders_loaded = load_shaders(); }},
    };

    for (auto &t : threads)
    {
        t.join();
    }

    if (!shaders_loaded)
    {
        return false;
    }

    create_ibl_light();

    // NOTE: we need shaders to be ready before creating materials
    create_material();
    id::id_type materials[]{default_mtl_id};
    id::id_type fembot_materials[]{fembot_mtl_id, fembot_mtl_id};

    geometry::InitInfo geometry_info{};
    geometry_info.material_count = _countof(materials);
    geometry_info.material_ids = &materials[0];

    geometry_info.geometry_content_id = lab_model_id;
    lab_entity_id = create_one_game_entity({}, {}, &geometry_info).get_id();

    geometry_info.geometry_content_id = fan_model_id;
    fan_entity_id = create_one_game_entity({.x = -10.47f, .y = 5.93f, .z = -6.7f}, {}, &geometry_info).get_id();
    engine_test::add_rotator(fan_entity_id, {.x = 1.f, .y = 0.f, .z = 0.f}, -math::two_pi);

    geometry_info.geometry_content_id = int_model_id;
    int_entity_id = create_one_game_entity({.x = 0.f, .y = 1.3f, .z = -6.6f}, {}, &geometry_info).get_id();
    engine_test::add_wibbly_wobbly(int_entity_id);

    geometry_info.geometry_content_id = fembot_model_id;
    geometry_info.material_count = _countof(fembot_materials);
    geometry_info.material_ids = &fembot_materials[0];
    fembot_entity_id =
        create_one_game_entity({.x = -6.f, .y = 0.f, .z = 10.f}, {.x = 0.f, .y = math::pi, .z = 0.f}, &geometry_info)
            .get_id();
    engine_test::add_rotator(fembot_entity_id, {.x = 0.f, .y = 1.f, .z = 0.f}, 0.1f * math::two_pi);

    geometry_info.geometry_content_id = sphere_model_id;
    geometry_info.material_count = 1;
    for (u32 i{0}; i < _countof(sphere_entity_ids); ++i)
    {
        const id::id_type id{pbr_mtl_ids[i]};
        id::id_type sphere_mtls[]{id};
        geometry_info.material_ids = &sphere_mtls[0];
        const f32 x{-6.f + i % 6};
        const f32 y{(i < 6) ? 7.f : 5.5f};
        const f32 z{x};
        sphere_entity_ids[i] = create_one_game_entity({.x = x, .y = y, .z = z}, {}, &geometry_info).get_id();
    }
    return true;
}

auto destroy_render_items() -> void
{
    const auto remove_if_alive = [](const game_entity::EntityId id)
    {
        if (game_entity::is_alive(id))
        {
            remove_game_entity(id);
        }
    };
    remove_if_alive(lab_entity_id);
    remove_if_alive(fan_entity_id);
    remove_if_alive(int_entity_id);
    remove_if_alive(fembot_entity_id);

    for (const game_entity::EntityId id : sphere_entity_ids)
    {
        remove_if_alive(id);
    }
    const game_entity::EntityId invalid_entity{id::invalid_id};
    lab_entity_id = fan_entity_id = int_entity_id = fembot_entity_id = invalid_entity;
    std::ranges::fill(sphere_entity_ids, invalid_entity);

    remove_model(lab_model_id);
    remove_model(fan_model_id);
    remove_model(int_model_id);
    remove_model(fembot_model_id);
    remove_model(sphere_model_id);

    if (ibl_light.is_valid())
    {
        graphics::remove_light(ibl_light.get_id(), 0);
    }

    // remove material
    if (id::is_valid(default_mtl_id))
    {
        content::destroy_resource(default_mtl_id, content::AssetType::material);
    }

    if (id::is_valid(fembot_mtl_id))
    {
        content::destroy_resource(fembot_mtl_id, content::AssetType::material);
    }

    for (const id::id_type id : pbr_mtl_ids)
    {
        if (id::is_valid(id))
        {
            content::destroy_resource(id, content::AssetType::material);
        }
    }

    // remove textures
    for (const id::id_type id : texture_ids)
    {
        if (id::is_valid(id))
        {
            content::destroy_resource(id, content::AssetType::texture);
        }
    }

    if (id::is_valid(ibl_brdf_lut_id))
    {
        content::destroy_resource(ibl_brdf_lut_id, content::AssetType::texture);
    }

    if (id::is_valid(ibl_diffuse_id))
    {
        content::destroy_resource(ibl_diffuse_id, content::AssetType::texture);
    }

    if (id::is_valid(ibl_specular_id))
    {
        content::destroy_resource(ibl_specular_id, content::AssetType::texture);
    }

    for (const content::ShaderPackGroup &group : shader_pack_groups)
    {
        content::remove_shader_group(group.id);
    }
    shader_pack_groups.clear();
    vs_id = ps_id = textured_ps_id = id::invalid_id;
}
#endif
