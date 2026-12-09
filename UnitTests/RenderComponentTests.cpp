// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/RenderComponents.h"

#include <doctest.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <ostream>
#include <string_view>

using namespace primal;

TEST_SUITE_BEGIN("render components");

namespace
{

auto reflected_component(const std::string_view name) -> const reflect::TypeInfo *
{
    const reflect::TypeInfo *const type{reflect::find_type(name)};
    CHECK(type != nullptr);
    if (type != nullptr)
    {
        CHECK(type->kind == reflect::TypeKind::component);
    }
    return type;
}

auto check_field(
    const reflect::TypeInfo *const type,
    const std::string_view name,
    const reflect::FieldType field_type,
    const u32 offset) -> const reflect::FieldInfo *
{
    if (type == nullptr)
    {
        return nullptr;
    }
    const reflect::FieldInfo *const field{reflect::find_field(*type, name)};
    CHECK(field != nullptr);
    if (field != nullptr)
    {
        CHECK(field->type == field_type);
        CHECK(field->offset == offset);
    }
    return field;
}

template <class T>
auto read_field(const void *const data, const reflect::TypeInfo &type, const std::string_view name) -> T
{
    const reflect::FieldInfo *const field{reflect::find_field(type, name)};
    CHECK(field != nullptr);
    if (field == nullptr)
    {
        return {};
    }
    T value{};
    std::memcpy(&value, static_cast<const std::byte *>(data) + field->offset, sizeof(T));
    return value;
}

auto read_component(const game_entity::Entity entity, const std::string_view name) -> const void *
{
    const u32 component{ecs::find_component(reflect::name_hash(name))};
    CHECK(component != u32_invalid_id);
    return component == u32_invalid_id ? nullptr : game_entity::world().get(entity.get_id(), component);
}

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

}

TEST_CASE("MeshRenderer is reflected")
{
    const reflect::TypeInfo *const type{reflected_component("render::MeshRenderer")};
    const reflect::FieldInfo *const geometry{
        check_field(type, "geometry", reflect::FieldType::u32, offsetof(render::MeshRenderer, geometry))};
    const reflect::FieldInfo *const materials{
        check_field(type, "materials", reflect::FieldType::array, offsetof(render::MeshRenderer, materials))};
    check_field(type, "material_count", reflect::FieldType::u32, offsetof(render::MeshRenderer, material_count));
    check_field(type, "visible", reflect::FieldType::boolean, offsetof(render::MeshRenderer, visible));
    if (materials != nullptr)
    {
        CHECK(materials->element_type == reflect::FieldType::u32);
        CHECK(materials->element_size == sizeof(id::id_type));
        CHECK(materials->count == render::max_mesh_materials);
    }
    static_cast<void>(geometry);
}

TEST_CASE("DirectionalLight is reflected")
{
    const reflect::TypeInfo *const type{reflected_component("render::DirectionalLight")};
    check_field(type, "color", reflect::FieldType::v3, offsetof(render::DirectionalLight, color));
    check_field(type, "intensity", reflect::FieldType::f32, offsetof(render::DirectionalLight, intensity));
    check_field(type, "light_set", reflect::FieldType::u64, offsetof(render::DirectionalLight, light_set));
    check_field(type, "enabled", reflect::FieldType::boolean, offsetof(render::DirectionalLight, enabled));
}

TEST_CASE("PointLight is reflected")
{
    const reflect::TypeInfo *const type{reflected_component("render::PointLight")};
    check_field(type, "color", reflect::FieldType::v3, offsetof(render::PointLight, color));
    check_field(type, "intensity", reflect::FieldType::f32, offsetof(render::PointLight, intensity));
    check_field(type, "attenuation", reflect::FieldType::v3, offsetof(render::PointLight, attenuation));
    check_field(type, "range", reflect::FieldType::f32, offsetof(render::PointLight, range));
    check_field(type, "light_set", reflect::FieldType::u64, offsetof(render::PointLight, light_set));
    check_field(type, "enabled", reflect::FieldType::boolean, offsetof(render::PointLight, enabled));
}

TEST_CASE("SpotLight is reflected")
{
    const reflect::TypeInfo *const type{reflected_component("render::SpotLight")};
    check_field(type, "color", reflect::FieldType::v3, offsetof(render::SpotLight, color));
    check_field(type, "intensity", reflect::FieldType::f32, offsetof(render::SpotLight, intensity));
    check_field(type, "attenuation", reflect::FieldType::v3, offsetof(render::SpotLight, attenuation));
    check_field(type, "range", reflect::FieldType::f32, offsetof(render::SpotLight, range));
    const reflect::FieldInfo *const umbra{
        check_field(type, "umbra", reflect::FieldType::f32, offsetof(render::SpotLight, umbra))};
    const reflect::FieldInfo *const penumbra{
        check_field(type, "penumbra", reflect::FieldType::f32, offsetof(render::SpotLight, penumbra))};
    check_field(type, "light_set", reflect::FieldType::u64, offsetof(render::SpotLight, light_set));
    check_field(type, "enabled", reflect::FieldType::boolean, offsetof(render::SpotLight, enabled));
    if (umbra != nullptr)
    {
        CHECK(umbra->meta.min == 0.f);
        CHECK(umbra->meta.max == 3.14f);
    }
    if (penumbra != nullptr)
    {
        CHECK(penumbra->meta.min == 0.f);
        CHECK(penumbra->meta.max == 3.14f);
    }
}

TEST_CASE("AmbientLight is reflected")
{
    const reflect::TypeInfo *const type{reflected_component("render::AmbientLight")};
    check_field(type, "color", reflect::FieldType::v3, offsetof(render::AmbientLight, color));
    check_field(type, "intensity", reflect::FieldType::f32, offsetof(render::AmbientLight, intensity));
    check_field(type, "diffuse_texture", reflect::FieldType::u32, offsetof(render::AmbientLight, diffuse_texture));
    check_field(type, "specular_texture", reflect::FieldType::u32, offsetof(render::AmbientLight, specular_texture));
    check_field(type, "brdf_lut_texture", reflect::FieldType::u32, offsetof(render::AmbientLight, brdf_lut_texture));
    check_field(type, "light_set", reflect::FieldType::u64, offsetof(render::AmbientLight, light_set));
    check_field(type, "enabled", reflect::FieldType::boolean, offsetof(render::AmbientLight, enabled));
}

TEST_CASE("Camera and Projection are reflected")
{
    const reflect::TypeInfo *const type{reflected_component("render::Camera")};
    const reflect::FieldInfo *const projection{
        check_field(type, "projection", reflect::FieldType::enumeration, offsetof(render::Camera, projection))};
    check_field(type, "up", reflect::FieldType::v3, offsetof(render::Camera, up));
    const reflect::FieldInfo *const field_of_view{
        check_field(type, "field_of_view", reflect::FieldType::f32, offsetof(render::Camera, field_of_view))};
    check_field(type, "aspect_ratio", reflect::FieldType::f32, offsetof(render::Camera, aspect_ratio));
    check_field(type, "view_width", reflect::FieldType::f32, offsetof(render::Camera, view_width));
    check_field(type, "view_height", reflect::FieldType::f32, offsetof(render::Camera, view_height));
    check_field(type, "near_z", reflect::FieldType::f32, offsetof(render::Camera, near_z));
    check_field(type, "far_z", reflect::FieldType::f32, offsetof(render::Camera, far_z));
    if (field_of_view != nullptr)
    {
        CHECK(field_of_view->meta.min == 0.01f);
        CHECK(field_of_view->meta.max == 0.99f);
    }
    REQUIRE(projection != nullptr);
    REQUIRE(projection->enum_info != nullptr);
    CHECK(projection->enum_info->name == std::string_view{"render::Projection"});
    REQUIRE(projection->enum_info->entries.size() == 2);
    CHECK(projection->enum_info->entries[0].name == std::string_view{"perspective"});
    CHECK(projection->enum_info->entries[0].value == 0);
    CHECK(projection->enum_info->entries[1].name == std::string_view{"orthographic"});
    CHECK(projection->enum_info->entries[1].value == 1);
}

TEST_CASE("an entity's render components read back through the reflection registry")
{
    transform::InitInfo transform{};
    const ScopedEntity entity{game_entity::create(game_entity::EntityInfo{.transform = &transform})};
    REQUIRE(entity.value.is_valid());
    ecs::World &world{game_entity::world()};
    const u32 camera_component{ecs::component_id<render::Camera>()};
    CHECK(world.get(entity.value.get_id(), camera_component) == nullptr);
    CHECK(world.get(id::invalid_id, camera_component) == nullptr);
    CHECK(world.get(entity.value.get_id(), u32_invalid_id) == nullptr);

    render::MeshRenderer mesh{};
    mesh.geometry = 101;
    mesh.materials = {7, 8, 9};
    mesh.material_count = 3;
    mesh.visible = false;
    const render::DirectionalLight directional{
        .color = {.x = 0.1f, .y = 0.2f, .z = 0.3f}, .intensity = 1.25f, .light_set = 11, .enabled = false};
    const render::PointLight point{
        .color = {.x = 0.4f, .y = 0.5f, .z = 0.6f},
        .intensity = 2.5f,
        .attenuation = {.x = 1.f, .y = 2.f, .z = 3.f},
        .range = 42.f,
        .light_set = 12,
        .enabled = true};
    const render::SpotLight spot{
        .color = {.x = 0.7f, .y = 0.8f, .z = 0.9f},
        .intensity = 3.5f,
        .attenuation = {.x = 4.f, .y = 5.f, .z = 6.f},
        .range = 24.f,
        .umbra = 0.4f,
        .penumbra = 0.8f,
        .light_set = 13,
        .enabled = false};
    const render::AmbientLight ambient{
        .color = {.x = 0.3f, .y = 0.2f, .z = 0.1f},
        .intensity = 0.75f,
        .diffuse_texture = 21,
        .specular_texture = 22,
        .brdf_lut_texture = 23,
        .light_set = 14,
        .enabled = true};
    const render::Camera camera{
        .projection = render::Projection::orthographic,
        .up = {.x = 0.f, .y = 0.f, .z = 1.f},
        .field_of_view = 0.37f,
        .aspect_ratio = 2.4f,
        .view_width = 1280.f,
        .view_height = 720.f,
        .near_z = 0.5f,
        .far_z = 500.f};

    world.add(entity.value.get_id(), mesh);
    world.add(entity.value.get_id(), directional);
    world.add(entity.value.get_id(), point);
    world.add(entity.value.get_id(), spot);
    world.add(entity.value.get_id(), ambient);
    world.add(entity.value.get_id(), camera);

    const reflect::TypeInfo *const mesh_type{reflected_component("render::MeshRenderer")};
    const void *const mesh_data{read_component(entity.value, "render::MeshRenderer")};
    REQUIRE(mesh_type != nullptr);
    REQUIRE(mesh_data != nullptr);
    CHECK(read_field<id::id_type>(mesh_data, *mesh_type, "geometry") == mesh.geometry);
    CHECK(
        read_field<std::array<id::id_type, render::max_mesh_materials>>(mesh_data, *mesh_type, "materials") ==
        mesh.materials);
    CHECK(read_field<u32>(mesh_data, *mesh_type, "material_count") == mesh.material_count);
    CHECK(read_field<bool>(mesh_data, *mesh_type, "visible") == mesh.visible);

    const reflect::TypeInfo *const directional_type{reflected_component("render::DirectionalLight")};
    const void *const directional_data{read_component(entity.value, "render::DirectionalLight")};
    REQUIRE(directional_type != nullptr);
    REQUIRE(directional_data != nullptr);
    const math::v3 directional_color{read_field<math::v3>(directional_data, *directional_type, "color")};
    CHECK(directional_color.x == directional.color.x);
    CHECK(directional_color.y == directional.color.y);
    CHECK(directional_color.z == directional.color.z);
    CHECK(read_field<f32>(directional_data, *directional_type, "intensity") == directional.intensity);
    CHECK(read_field<u64>(directional_data, *directional_type, "light_set") == directional.light_set);
    CHECK(read_field<bool>(directional_data, *directional_type, "enabled") == directional.enabled);

    const reflect::TypeInfo *const point_type{reflected_component("render::PointLight")};
    const void *const point_data{read_component(entity.value, "render::PointLight")};
    REQUIRE(point_type != nullptr);
    REQUIRE(point_data != nullptr);
    const math::v3 point_color{read_field<math::v3>(point_data, *point_type, "color")};
    const math::v3 point_attenuation{read_field<math::v3>(point_data, *point_type, "attenuation")};
    CHECK(point_color.x == point.color.x);
    CHECK(point_color.y == point.color.y);
    CHECK(point_color.z == point.color.z);
    CHECK(point_attenuation.x == point.attenuation.x);
    CHECK(point_attenuation.y == point.attenuation.y);
    CHECK(point_attenuation.z == point.attenuation.z);
    CHECK(read_field<f32>(point_data, *point_type, "intensity") == point.intensity);
    CHECK(read_field<f32>(point_data, *point_type, "range") == point.range);
    CHECK(read_field<u64>(point_data, *point_type, "light_set") == point.light_set);
    CHECK(read_field<bool>(point_data, *point_type, "enabled") == point.enabled);

    const reflect::TypeInfo *const spot_type{reflected_component("render::SpotLight")};
    const void *const spot_data{read_component(entity.value, "render::SpotLight")};
    REQUIRE(spot_type != nullptr);
    REQUIRE(spot_data != nullptr);
    const math::v3 spot_color{read_field<math::v3>(spot_data, *spot_type, "color")};
    const math::v3 spot_attenuation{read_field<math::v3>(spot_data, *spot_type, "attenuation")};
    CHECK(spot_color.x == spot.color.x);
    CHECK(spot_color.y == spot.color.y);
    CHECK(spot_color.z == spot.color.z);
    CHECK(spot_attenuation.x == spot.attenuation.x);
    CHECK(spot_attenuation.y == spot.attenuation.y);
    CHECK(spot_attenuation.z == spot.attenuation.z);
    CHECK(read_field<f32>(spot_data, *spot_type, "intensity") == spot.intensity);
    CHECK(read_field<f32>(spot_data, *spot_type, "range") == spot.range);
    CHECK(read_field<f32>(spot_data, *spot_type, "umbra") == spot.umbra);
    CHECK(read_field<f32>(spot_data, *spot_type, "penumbra") == spot.penumbra);
    CHECK(read_field<u64>(spot_data, *spot_type, "light_set") == spot.light_set);
    CHECK(read_field<bool>(spot_data, *spot_type, "enabled") == spot.enabled);

    const reflect::TypeInfo *const ambient_type{reflected_component("render::AmbientLight")};
    const void *const ambient_data{read_component(entity.value, "render::AmbientLight")};
    REQUIRE(ambient_type != nullptr);
    REQUIRE(ambient_data != nullptr);
    const math::v3 ambient_color{read_field<math::v3>(ambient_data, *ambient_type, "color")};
    CHECK(ambient_color.x == ambient.color.x);
    CHECK(ambient_color.y == ambient.color.y);
    CHECK(ambient_color.z == ambient.color.z);
    CHECK(read_field<f32>(ambient_data, *ambient_type, "intensity") == ambient.intensity);
    CHECK(read_field<id::id_type>(ambient_data, *ambient_type, "diffuse_texture") == ambient.diffuse_texture);
    CHECK(read_field<id::id_type>(ambient_data, *ambient_type, "specular_texture") == ambient.specular_texture);
    CHECK(read_field<id::id_type>(ambient_data, *ambient_type, "brdf_lut_texture") == ambient.brdf_lut_texture);
    CHECK(read_field<u64>(ambient_data, *ambient_type, "light_set") == ambient.light_set);
    CHECK(read_field<bool>(ambient_data, *ambient_type, "enabled") == ambient.enabled);

    const reflect::TypeInfo *const camera_type{reflected_component("render::Camera")};
    const void *const camera_data{read_component(entity.value, "render::Camera")};
    REQUIRE(camera_type != nullptr);
    REQUIRE(camera_data != nullptr);
    CHECK(read_field<render::Projection>(camera_data, *camera_type, "projection") == camera.projection);
    const math::v3 camera_up{read_field<math::v3>(camera_data, *camera_type, "up")};
    CHECK(camera_up.x == camera.up.x);
    CHECK(camera_up.y == camera.up.y);
    CHECK(camera_up.z == camera.up.z);
    CHECK(read_field<f32>(camera_data, *camera_type, "field_of_view") == camera.field_of_view);
    CHECK(read_field<f32>(camera_data, *camera_type, "aspect_ratio") == camera.aspect_ratio);
    CHECK(read_field<f32>(camera_data, *camera_type, "view_width") == camera.view_width);
    CHECK(read_field<f32>(camera_data, *camera_type, "view_height") == camera.view_height);
    CHECK(read_field<f32>(camera_data, *camera_type, "near_z") == camera.near_z);
    CHECK(read_field<f32>(camera_data, *camera_type, "far_z") == camera.far_z);
}

TEST_SUITE_END();
