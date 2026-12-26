// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/GraphicsPlatformInterface.h"
#include "Graphics/Picking.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"

#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace primal;

TEST_SUITE_BEGIN("graphics scene");

namespace
{

struct AddRenderItemCall
{
    id::id_type entity{id::invalid_id};
    id::id_type geometry{id::invalid_id};
    u32 material_count{0};
    std::vector<id::id_type> material_ids;
};

struct FakeBackend
{
    std::vector<AddRenderItemCall> added;
    std::vector<id::id_type> removed;
    id::id_type next_item_id{1000};
};

FakeBackend backend{};

auto fake_add_render_item(
    const id::id_type entity_id,
    const id::id_type geometry_content_id,
    const u32 material_count,
    const id::id_type *const material_ids) -> id::id_type
{
    AddRenderItemCall call{.entity = entity_id, .geometry = geometry_content_id, .material_count = material_count};
    if (material_ids != nullptr)
    {
        call.material_ids.assign(material_ids, material_ids + material_count);
    }
    backend.added.push_back(call);
    return backend.next_item_id++;
}

auto fake_remove_render_item(const id::id_type id) -> void
{
    backend.removed.push_back(id);
}

struct ScopedFakeBackend
{
    ScopedFakeBackend()
    {
        backend = {};
        graphics::PlatformInterface platform_interface{};
        platform_interface.resources.add_render_item = fake_add_render_item;
        platform_interface.resources.remove_render_item = fake_remove_render_item;
        CHECK(graphics::set_platform_interface(platform_interface));
    }

    ~ScopedFakeBackend()
    {
        graphics::scene::release();
        backend = {};
    }

    ScopedFakeBackend(const ScopedFakeBackend &) = delete;
    auto operator=(const ScopedFakeBackend &) -> ScopedFakeBackend & = delete;
    ScopedFakeBackend(ScopedFakeBackend &&) = delete;
    auto operator=(ScopedFakeBackend &&) -> ScopedFakeBackend & = delete;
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

auto render_component(const id::id_type geometry, const u32 material_count, const id::id_type first_material)
    -> render::MeshRenderer
{
    render::MeshRenderer mesh{};
    mesh.geometry = geometry;
    mesh.material_count = material_count;
    for (u32 i{0}; i < material_count; ++i)
    {
        mesh.materials[i] = first_material + i;
    }
    return mesh;
}

}

TEST_CASE("an entity with a MeshRenderer gets one render item on prepare")
{
    const ScopedFakeBackend fake{};
    transform::InitInfo transform{};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());
    const id::id_type entity_id{static_cast<id::id_type>(entity.value.get_id())};

    const render::MeshRenderer mesh{render_component(101, 3, 7)};
    game_entity::world().add(entity_id, mesh);

    graphics::scene::prepare();

    REQUIRE(backend.added.size() == 1);
    CHECK(backend.added[0].entity == entity_id);
    CHECK(backend.added[0].geometry == 101);
    CHECK(backend.added[0].material_count == 3);
    CHECK((backend.added[0].material_ids == std::vector<id::id_type>{7, 8, 9}));
    CHECK(backend.removed.empty());
    CHECK(graphics::scene::render_item_of(entity_id) == 1000);
    const graphics::scene::Stats statistics{graphics::scene::stats()};
    CHECK(statistics.render_items == 1);
    CHECK(statistics.visible_render_items == 1);

    graphics::scene::prepare();
    CHECK(backend.added.size() == 1);
    CHECK(backend.removed.empty());
}

TEST_CASE("changing a MeshRenderer's geometry or materials replaces the render item")
{
    const ScopedFakeBackend fake{};
    transform::InitInfo transform{};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());
    const id::id_type entity_id{static_cast<id::id_type>(entity.value.get_id())};

    game_entity::world().add(entity_id, render_component(101, 3, 7));
    graphics::scene::prepare();
    REQUIRE(graphics::scene::render_item_of(entity_id) == 1000);

    render::MeshRenderer *const component{game_entity::world().write<render::MeshRenderer>(entity_id)};
    REQUIRE(component != nullptr);
    component->geometry = 202;
    component->material_count = 2;
    component->materials = {11, 12};
    graphics::scene::prepare();

    REQUIRE(backend.removed.size() == 1);
    CHECK(backend.removed[0] == 1000);
    REQUIRE(backend.added.size() == 2);
    CHECK(backend.added[1].entity == entity_id);
    CHECK(backend.added[1].geometry == 202);
    CHECK(backend.added[1].material_count == 2);
    CHECK((backend.added[1].material_ids == std::vector<id::id_type>{11, 12}));
    CHECK(graphics::scene::render_item_of(entity_id) == 1001);
    const graphics::scene::Stats statistics{graphics::scene::stats()};
    CHECK(statistics.render_items == 1);
    CHECK(statistics.visible_render_items == 1);
}

TEST_CASE("a hidden mesh keeps its render item but is not in the visible list")
{
    const ScopedFakeBackend fake{};
    transform::InitInfo transform{};
    const ScopedEntity entity{create_entity(transform)};
    REQUIRE(entity.value.is_valid());
    const id::id_type entity_id{static_cast<id::id_type>(entity.value.get_id())};

    game_entity::world().add(entity_id, render_component(101, 1, 7));
    graphics::scene::prepare();
    REQUIRE(graphics::scene::stats().visible_render_items == 1);

    game_entity::world().write<render::MeshRenderer>(entity_id)->visible = false;
    graphics::scene::prepare();

    CHECK(backend.added.size() == 1);
    CHECK(backend.removed.empty());
    CHECK(graphics::scene::render_item_of(entity_id) == 1000);
    const graphics::scene::Stats hidden_statistics{graphics::scene::stats()};
    CHECK(hidden_statistics.render_items == 1);
    CHECK(hidden_statistics.visible_render_items == 0);
    graphics::FrameInfo hidden_frame{};
    hidden_frame.camera_entity = entity_id;
    graphics::scene::fill_frame_info(hidden_frame, 0);
    CHECK(hidden_frame.render_item_count == 0);

    game_entity::world().write<render::MeshRenderer>(entity_id)->visible = true;
    graphics::scene::prepare();
    CHECK(graphics::scene::stats().visible_render_items == 1);
    CHECK(backend.added.size() == 1);
    CHECK(backend.removed.empty());
}

TEST_CASE("removing a MeshRenderer or its entity releases the render item")
{
    const ScopedFakeBackend fake{};
    transform::InitInfo first_transform{};
    transform::InitInfo second_transform{};
    const ScopedEntity first{create_entity(first_transform)};
    const ScopedEntity second{create_entity(second_transform)};
    REQUIRE(first.value.is_valid());
    REQUIRE(second.value.is_valid());
    const id::id_type first_id{static_cast<id::id_type>(first.value.get_id())};
    const id::id_type second_id{static_cast<id::id_type>(second.value.get_id())};

    ecs::World &world{game_entity::world()};
    world.add(first_id, render_component(5, 1, 3));
    world.add(second_id, render_component(6, 1, 4));
    graphics::scene::prepare();
    REQUIRE(graphics::scene::render_item_of(first_id) == 1000);
    REQUIRE(graphics::scene::render_item_of(second_id) == 1001);
    REQUIRE(graphics::scene::stats().render_items == 2);

    world.remove<render::MeshRenderer>(first_id);
    graphics::scene::prepare();
    REQUIRE(backend.removed.size() == 1);
    CHECK(backend.removed[0] == 1000);
    CHECK(graphics::scene::render_item_of(first_id) == id::invalid_id);
    CHECK(graphics::scene::render_item_of(second_id) == 1001);
    CHECK(graphics::scene::stats().render_items == 1);

    game_entity::remove(second.value.get_id());
    graphics::scene::prepare();
    REQUIRE(backend.removed.size() == 2);
    CHECK(backend.removed[1] == 1001);
    CHECK(graphics::scene::render_item_of(second_id) == id::invalid_id);
    CHECK(graphics::scene::stats().render_items == 0);
}

TEST_CASE("fill_frame_info fills the visible render items and their distances to the camera")
{
    const ScopedFakeBackend fake{};
    transform::InitInfo camera_transform{};
    transform::InitInfo mesh_transform{.position = {3.f, 4.f, 0.f}};
    const ScopedEntity camera{create_entity(camera_transform)};
    const ScopedEntity mesh{create_entity(mesh_transform)};
    REQUIRE(camera.value.is_valid());
    REQUIRE(mesh.value.is_valid());
    const id::id_type camera_id{static_cast<id::id_type>(camera.value.get_id())};
    const id::id_type mesh_id{static_cast<id::id_type>(mesh.value.get_id())};

    game_entity::world().add(mesh_id, render_component(55, 1, 1));
    graphics::scene::prepare();
    REQUIRE(graphics::scene::render_item_of(mesh_id) == 1000);

    graphics::FrameInfo frame{};
    frame.camera_entity = camera_id;
    graphics::scene::fill_frame_info(frame, 0);
    REQUIRE(frame.render_item_count == 1);
    REQUIRE(frame.render_item_ids != nullptr);
    REQUIRE(frame.thresholds != nullptr);
    CHECK(frame.render_item_ids[0] == 1000);
    CHECK(std::abs(frame.thresholds[0] - 5.f) <= 1e-3f);

    graphics::FrameInfo invalid_camera_frame{};
    invalid_camera_frame.camera_entity = id::invalid_id;
    graphics::scene::fill_frame_info(invalid_camera_frame, 0);
    CHECK(invalid_camera_frame.render_item_count == 0);
    CHECK(invalid_camera_frame.render_item_ids == nullptr);
    CHECK(invalid_camera_frame.thresholds == nullptr);

    game_entity::remove(camera.value.get_id());
    graphics::FrameInfo dead_camera_frame{};
    dead_camera_frame.camera_entity = camera_id;
    graphics::scene::fill_frame_info(dead_camera_frame, 0);
    CHECK(dead_camera_frame.render_item_count == 0);
    CHECK(dead_camera_frame.render_item_ids == nullptr);
    CHECK(dead_camera_frame.thresholds == nullptr);
}

TEST_CASE("each surface of a frame keeps its own LOD thresholds")
{
    const ScopedFakeBackend fake{};
    transform::InitInfo first_camera_transform{};
    transform::InitInfo second_camera_transform{.position = {100.f, 0.f, 0.f}};
    transform::InitInfo mesh_transform{.position = {3.f, 4.f, 0.f}};
    const ScopedEntity first_camera{create_entity(first_camera_transform)};
    const ScopedEntity second_camera{create_entity(second_camera_transform)};
    const ScopedEntity mesh{create_entity(mesh_transform)};
    REQUIRE(first_camera.value.is_valid());
    REQUIRE(second_camera.value.is_valid());
    REQUIRE(mesh.value.is_valid());
    const id::id_type first_camera_id{static_cast<id::id_type>(first_camera.value.get_id())};
    const id::id_type second_camera_id{static_cast<id::id_type>(second_camera.value.get_id())};
    const id::id_type mesh_id{static_cast<id::id_type>(mesh.value.get_id())};

    game_entity::world().add(mesh_id, render_component(55, 1, 1));
    graphics::scene::prepare();
    REQUIRE(graphics::scene::render_item_of(mesh_id) == 1000);

    graphics::FrameInfo first_frame{};
    first_frame.camera_entity = first_camera_id;
    graphics::scene::fill_frame_info(first_frame, 0);
    REQUIRE(first_frame.render_item_count == 1);
    REQUIRE(first_frame.thresholds != nullptr);
    const f32 first_distance{first_frame.thresholds[0]};

    graphics::FrameInfo second_frame{};
    second_frame.camera_entity = second_camera_id;
    graphics::scene::fill_frame_info(second_frame, 1);
    REQUIRE(second_frame.render_item_count == 1);
    REQUIRE(second_frame.thresholds != nullptr);
    const f32 second_distance{second_frame.thresholds[0]};

    // The second surface's camera is farther away, and the first surface's thresholds are still its own.
    CHECK(std::abs(first_distance - 5.f) <= 1e-3f);
    CHECK(second_distance > first_distance);

    graphics::FrameInfo first_frame_again{};
    first_frame_again.camera_entity = first_camera_id;
    graphics::scene::fill_frame_info(first_frame_again, 0);
    REQUIRE(first_frame_again.thresholds != nullptr);
    CHECK(std::abs(first_frame_again.thresholds[0] - first_distance) <= 1e-3f);
}

TEST_CASE("the outline's render items are found by their entity")
{
    // An entity's items are next to each other.
    const std::vector<id::id_type> items{7, 7, 3, 9, 9, 9, 4};
    utl::vector<u32> found;
    found.push_back(99); // from the frame before
    const auto find{[&](const std::vector<id::id_type> &outlined)
                    {
                        graphics::find_outlined_items(items, outlined, found);
                        return std::vector<u32>(found.begin(), found.end());
                    }};
    CHECK(find({9, 7}) == std::vector<u32>{0, 1, 3, 4, 5});
    CHECK(find({4}) == std::vector<u32>{6});
    CHECK(find({5, id::invalid_id}).empty());
    CHECK(find({}).empty());
}

TEST_CASE("graphics::scene::release removes every render item")
{
    const ScopedFakeBackend fake{};
    transform::InitInfo first_transform{};
    transform::InitInfo second_transform{};
    const ScopedEntity first{create_entity(first_transform)};
    const ScopedEntity second{create_entity(second_transform)};
    REQUIRE(first.value.is_valid());
    REQUIRE(second.value.is_valid());
    const id::id_type first_id{static_cast<id::id_type>(first.value.get_id())};
    const id::id_type second_id{static_cast<id::id_type>(second.value.get_id())};

    ecs::World &world{game_entity::world()};
    world.add(first_id, render_component(5, 1, 3));
    world.add(second_id, render_component(6, 1, 4));
    graphics::scene::prepare();
    REQUIRE(backend.added.size() == 2);
    const id::id_type first_item{graphics::scene::render_item_of(first_id)};
    const id::id_type second_item{graphics::scene::render_item_of(second_id)};
    REQUIRE(first_item != id::invalid_id);
    REQUIRE(second_item != id::invalid_id);

    graphics::scene::release();

    CHECK(backend.removed.size() == 2);
    std::vector<id::id_type> removed{backend.removed};
    std::sort(removed.begin(), removed.end());
    const std::vector<id::id_type> expected{first_item, second_item};
    auto sorted_expected{expected};
    std::sort(sorted_expected.begin(), sorted_expected.end());
    CHECK(removed == sorted_expected);
    CHECK(graphics::scene::stats().render_items == 0);
    CHECK(graphics::scene::stats().visible_render_items == 0);
    CHECK(graphics::scene::render_item_of(first_id) == id::invalid_id);
    CHECK(graphics::scene::render_item_of(second_id) == id::invalid_id);
}

TEST_SUITE_END();
