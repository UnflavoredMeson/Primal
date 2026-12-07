// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#ifdef _MSC_VER
#pragma warning(disable : 4530)
#endif

#include "../Engine/Components/Entity.h"
#include "../Engine/Components/Transform.h"
#include "ECS/Ecs.h"
#include "Utilities/MathSimd.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <vector>

import primal.frame;
import primal.jobs;

using namespace primal;

TEST_SUITE_BEGIN("hierarchy");

namespace
{

auto is_near(const f32 value, const f32 expected, const f32 tolerance = 1e-4f) -> bool
{
    return std::abs(value - expected) < tolerance;
}

auto create_entity(transform::InitInfo &info) -> game_entity::Entity
{
    return game_entity::create(game_entity::EntityInfo{.transform = &info});
}

auto matrix_values(const math::m4x4 &matrix) -> std::array<f32, 16>
{
    return std::bit_cast<std::array<f32, 16>>(matrix);
}

auto world_position(const game_entity::Entity entity) -> math::v3
{
    math::m4x4 to_world{};
    math::m4x4 world_to_local{};
    transform::get_transform_matrices(entity.get_id(), to_world, world_to_local);
    return {to_world._41, to_world._42, to_world._43};
}

class ScopedHierarchyJobPool
{
  public:
    explicit ScopedHierarchyJobPool(const u32 worker_count = 2)
    {
        if (!jobs::initialize(worker_count))
        {
            throw std::runtime_error{"Could not initialize the job system."};
        }
    }

    ~ScopedHierarchyJobPool()
    {
        jobs::shutdown();
    }

    ScopedHierarchyJobPool(const ScopedHierarchyJobPool &) = delete;
    auto operator=(const ScopedHierarchyJobPool &) -> ScopedHierarchyJobPool & = delete;
    ScopedHierarchyJobPool(ScopedHierarchyJobPool &&) = delete;
    auto operator=(ScopedHierarchyJobPool &&) -> ScopedHierarchyJobPool & = delete;
};

}

TEST_CASE("a new entity has the six transform components")
{
    transform::InitInfo info{
        .position = {2.f, -3.f, 4.f}, .rotation = {0.f, 0.f, 0.38268343f, 0.9238795f}, .scale = {2.f, 3.f, 4.f}};
    const game_entity::Entity entity{create_entity(info)};
    const ecs::entity_id id{entity.get_id()};
    const ecs::World &world{game_entity::world()};

    CHECK(world.has<transform::Position>(id));
    CHECK(world.has<transform::Rotation>(id));
    CHECK(world.has<transform::Scale>(id));
    CHECK(world.has<transform::LocalFrame>(id));
    CHECK(world.has<transform::LocalToWorld>(id));
    CHECK(world.has<transform::WorldToLocal>(id));

    const auto *const position{world.get<transform::Position>(id)};
    const auto *const rotation{world.get<transform::Rotation>(id)};
    const auto *const scale{world.get<transform::Scale>(id)};
    CHECK(position->value.x == info.position[0]);
    CHECK(position->value.y == info.position[1]);
    CHECK(position->value.z == info.position[2]);
    CHECK(rotation->value.w == info.rotation[3]);
    CHECK(scale->value.x == info.scale[0]);
    CHECK(scale->value.y == info.scale[1]);
    CHECK(scale->value.z == info.scale[2]);

    const math::vec quaternion{math::load(rotation->value)};
    const math::vec translation{math::load(position->value)};
    const math::vec dimensions{math::load(scale->value)};
    math::m4x4 expected_world{};
    math::store(expected_world, math::affine_transform(dimensions, math::vec_zero(), quaternion, translation));
    const auto expected_values{matrix_values(expected_world)};
    const auto *const local_to_world{world.get<transform::LocalToWorld>(id)};
    const auto actual_values{matrix_values(local_to_world->value)};
    for (u32 i{0}; i < actual_values.size(); ++i)
    {
        CHECK(is_near(actual_values[i], expected_values[i]));
    }

    math::m4x4 product{};
    math::store(
        product,
        math::mul(math::load(world.get<transform::WorldToLocal>(id)->value), math::load(local_to_world->value)));
    const auto product_values{matrix_values(product)};
    for (u32 row{0}; row < 3; ++row)
    {
        for (u32 column{0}; column < 3; ++column)
        {
            CHECK(is_near(product_values[row * 4 + column], row == column ? 1.f : 0.f));
        }
    }
    game_entity::remove(entity.get_id());
}

TEST_CASE("the default rotation is the identity")
{
    transform::InitInfo info{};
    const game_entity::Entity entity{create_entity(info)};
    const math::v4 rotation{entity.transform().local_rotation()};

    CHECK(rotation.x == 0.f);
    CHECK(rotation.y == 0.f);
    CHECK(rotation.z == 0.f);
    CHECK(rotation.w == 1.f);
    game_entity::remove(entity.get_id());
}

TEST_CASE("parent transforms propagate through the hierarchy and cycles are rejected")
{
    transform::InitInfo root_info{.position = {1.f, 0.f, 0.f}};
    transform::InitInfo child_info{.position = {2.f, 0.f, 0.f}};
    transform::InitInfo grandchild_info{.position = {3.f, 0.f, 0.f}};
    const game_entity::Entity root{create_entity(root_info)};
    const game_entity::Entity child{create_entity(child_info)};
    const game_entity::Entity grandchild{create_entity(grandchild_info)};

    CHECK(game_entity::set_parent(child.get_id(), root.get_id(), transform::KeepWorld::no));
    CHECK(is_near(child.local_position().x, 2.f));
    CHECK(game_entity::set_parent(grandchild.get_id(), child.get_id(), transform::KeepWorld::no));
    transform::update_matrices();
    CHECK(is_near(world_position(grandchild).x, 6.f));
    CHECK(root.children().size() == 1);
    CHECK(child.parent().get_id() == root.get_id());
    CHECK(child.children().size() == 1);

    root.set_position({4.f, 0.f, 0.f});
    transform::update_matrices();
    CHECK(is_near(world_position(grandchild).x, 9.f));

    CHECK_FALSE(game_entity::set_parent(root.get_id(), grandchild.get_id(), transform::KeepWorld::no));
    CHECK_FALSE(game_entity::set_parent(child.get_id(), child.get_id(), transform::KeepWorld::no));
    CHECK_FALSE(root.parent().is_valid());
    CHECK(grandchild.parent().get_id() == child.get_id());

    game_entity::remove(root.get_id());
    CHECK_FALSE(game_entity::is_alive(root.get_id()));
    CHECK_FALSE(game_entity::is_alive(child.get_id()));
    CHECK_FALSE(game_entity::is_alive(grandchild.get_id()));
}

TEST_CASE("KeepWorld preserves transforms when reparenting and detaching")
{
    transform::InitInfo first_parent_info{.position = {10.f, 0.f, 0.f}, .scale = {2.f, 2.f, 2.f}};
    transform::InitInfo second_parent_info{.position = {100.f, 0.f, 0.f}, .scale = {4.f, 4.f, 4.f}};
    transform::InitInfo child_info{.position = {2.f, 0.f, 0.f}};
    const game_entity::Entity first_parent{create_entity(first_parent_info)};
    const game_entity::Entity second_parent{create_entity(second_parent_info)};
    const game_entity::Entity child{create_entity(child_info)};

    CHECK(game_entity::set_parent(child.get_id(), first_parent.get_id(), transform::KeepWorld::no));
    transform::update_matrices();
    CHECK(is_near(world_position(child).x, 14.f));
    CHECK(game_entity::set_parent(child.get_id(), second_parent.get_id(), transform::KeepWorld::yes));
    CHECK(is_near(world_position(child).x, 14.f));
    CHECK(is_near(child.local_position().x, -21.5f));
    CHECK(is_near(child.transform().scale().x, 2.f));

    CHECK(game_entity::set_parent(child.get_id(), game_entity::EntityId{id::invalid_id}, transform::KeepWorld::yes));
    CHECK_FALSE(child.parent().is_valid());
    CHECK_FALSE(game_entity::world().has<transform::Parent>(child.get_id()));
    CHECK_FALSE(game_entity::world().has<transform::HierarchyDepth>(child.get_id()));
    CHECK(is_near(world_position(child).x, 14.f));
    CHECK(is_near(child.local_scale().x, 2.f));
    CHECK(first_parent.children().empty());
    CHECK(second_parent.children().empty());

    game_entity::remove(first_parent.get_id());
    game_entity::remove(second_parent.get_id());
    game_entity::remove(child.get_id());
}

TEST_CASE("entity creation and queued commands support parent relationships")
{
    transform::InitInfo parent_info{.position = {5.f, 0.f, 0.f}};
    transform::InitInfo child_info{.position = {2.f, 0.f, 0.f}};
    const game_entity::Entity parent{create_entity(parent_info)};
    const game_entity::EntityInfo info{.transform = &child_info, .parent = parent.get_id()};
    const game_entity::Entity child{game_entity::create(info)};
    CHECK(child.parent().get_id() == parent.get_id());

    transform::InitInfo other_parent_info{};
    const game_entity::Entity other_parent{create_entity(other_parent_info)};
    game_entity::queue_set_parent(child.get_id(), other_parent.get_id(), transform::KeepWorld::yes);
    game_entity::remove(other_parent.get_id());
    frame::run(0.f, [] {});
    CHECK(child.parent().get_id() == parent.get_id());

    game_entity::queue_set_parent(child.get_id(), game_entity::EntityId{id::invalid_id}, transform::KeepWorld::yes);
    CHECK(child.parent().get_id() == parent.get_id());
    frame::run(0.f, [] {});
    CHECK_FALSE(child.parent().is_valid());
    CHECK(parent.children().empty());

    game_entity::queue_set_parent(child.get_id(), parent.get_id(), transform::KeepWorld::yes);
    game_entity::remove(child.get_id());
    frame::run(0.f, [] {});
    CHECK(parent.children().empty());

    game_entity::remove(parent.get_id());
}

TEST_CASE("KeepWorld preserves a child position under a rotated parent")
{
    constexpr f32 half_sqrt_two{0.70710678f};
    transform::InitInfo parent_info{.position = {10.f, 0.f, 0.f}, .rotation = {0.f, half_sqrt_two, 0.f, half_sqrt_two}};
    transform::InitInfo child_info{.position = {0.f, 0.f, 5.f}};
    const game_entity::Entity parent{create_entity(parent_info)};
    const game_entity::Entity child{create_entity(child_info)};

    CHECK(game_entity::set_parent(child.get_id(), parent.get_id(), transform::KeepWorld::yes));
    const math::v3 position{child.position()};

    CHECK(is_near(position.x, 0.f));
    CHECK(is_near(position.y, 0.f));
    CHECK(is_near(position.z, 5.f));
    CHECK_FALSE(is_near(child.local_position().z, child_info.position[2]));
    game_entity::remove(parent.get_id());
}

TEST_CASE("a child follows its parent's position, rotation and scale")
{
    constexpr f32 half_sqrt_two{0.70710678f};
    transform::InitInfo parent_info{
        .position = {10.f, 0.f, 0.f}, .rotation = {0.f, 0.f, half_sqrt_two, half_sqrt_two}, .scale = {2.f, 1.f, 1.f}};
    transform::InitInfo child_info{.position = {1.f, 0.f, 0.f}};
    const game_entity::Entity parent{create_entity(parent_info)};
    const game_entity::Entity child{create_entity(child_info)};
    CHECK(game_entity::set_parent(child.get_id(), parent.get_id(), transform::KeepWorld::no));

    transform::update_matrices();
    const math::v3 initial_world_position{world_position(child)};
    CHECK(is_near(initial_world_position.x, 10.f));
    CHECK(is_near(initial_world_position.y, 2.f));

    parent.set_position({20.f, 0.f, 0.f});
    const math::v3 before_matrix_update{world_position(child)};
    CHECK(is_near(before_matrix_update.x, 20.f));
    CHECK(is_near(before_matrix_update.y, 2.f));
    transform::update_matrices();
    const math::v3 after_matrix_update{world_position(child)};
    CHECK(is_near(after_matrix_update.x, 20.f));
    CHECK(is_near(after_matrix_update.y, 2.f));

    child.set_local_position({3.f, 0.f, 0.f});
    CHECK(is_near(child.local_position().x, 3.f));
    CHECK(is_near(world_position(child).y, 6.f));
    game_entity::remove(parent.get_id());
}

TEST_CASE("world rotation and position convert through a rotated non-uniform parent")
{
    transform::InitInfo parent_info{.rotation = {0.f, 0.f, 0.38268343f, 0.9238795f}, .scale = {2.f, 1.f, 1.f}};
    transform::InitInfo child_info{};
    const game_entity::Entity parent{create_entity(parent_info)};
    const game_entity::Entity child{create_entity(child_info)};
    CHECK(game_entity::set_parent(child.get_id(), parent.get_id(), transform::KeepWorld::no));
    transform::update_matrices();

    child.set_position({3.f, 4.f, 5.f});
    child.set_rotation({0.f, 0.f, 0.f, 1.f});
    const math::v3 position{child.position()};
    CHECK(is_near(position.x, 3.f));
    CHECK(is_near(position.y, 4.f));
    CHECK(is_near(position.z, 5.f));

    const math::v4 local_rotation{child.local_rotation()};
    CHECK(is_near(local_rotation.x, 0.f));
    CHECK(is_near(local_rotation.y, 0.f));
    CHECK(is_near(local_rotation.z, -0.38268343f));
    CHECK(is_near(local_rotation.w, 0.9238795f));
    // Non-uniform scale combined with rotations can shear; world scale is the matrix decomposition's approximation.
    const math::v3 world_scale{child.scale()};
    CHECK(std::isfinite(world_scale.x));
    CHECK(std::isfinite(world_scale.y));
    transform::update_matrices();
    const math::v3 updated_position{child.position()};
    CHECK(is_near(updated_position.x, 3.f));
    CHECK(is_near(updated_position.y, 4.f));
    CHECK(is_near(updated_position.z, 5.f));
    game_entity::remove(parent.get_id());
}

TEST_CASE("world-space child writes land correctly when the parent moves in the same batch")
{
    transform::InitInfo parent_info{};
    transform::InitInfo child_info{.position = {2.f, 0.f, 0.f}};
    const game_entity::Entity parent{create_entity(parent_info)};
    const game_entity::Entity child{create_entity(child_info)};
    CHECK(game_entity::set_parent(child.get_id(), parent.get_id(), transform::KeepWorld::no));
    transform::update_matrices();

    const std::array<transform::ComponentCache, 2> changes{
        transform::ComponentCache{
            .position = {20.f, 0.f, 0.f},
            .id = child.transform().get_id(),
            .flags = transform::ComponentFlags::position},
        transform::ComponentCache{
            .position = {10.f, 0.f, 0.f},
            .id = parent.transform().get_id(),
            .flags = transform::ComponentFlags::position}};
    transform::update(changes.data(), static_cast<u32>(changes.size()));
    transform::update_matrices();

    CHECK(is_near(child.local_position().x, 10.f));
    CHECK(is_near(world_position(child).x, 20.f));
    game_entity::remove(parent.get_id());
}

TEST_CASE("a child in its parent's chunk updates from a per-entity parent flag")
{
    transform::InitInfo root_info{.position = {1.f, 0.f, 0.f}};
    transform::InitInfo parent_info{.position = {2.f, 0.f, 0.f}};
    transform::InitInfo child_info{.position = {3.f, 0.f, 0.f}};
    const game_entity::Entity root{create_entity(root_info)};
    const game_entity::Entity parent{create_entity(parent_info)};
    const game_entity::Entity child{create_entity(child_info)};
    CHECK(game_entity::set_parent(parent.get_id(), root.get_id(), transform::KeepWorld::no));
    CHECK(game_entity::set_parent(child.get_id(), parent.get_id(), transform::KeepWorld::no));
    transform::update_matrices();

    root.set_position({4.f, 0.f, 0.f});
    transform::update_matrices();

    const transform::LocalToWorld *const to_world{game_entity::world().get<transform::LocalToWorld>(child.get_id())};
    CHECK(is_near(to_world->value._41, 9.f));
    game_entity::remove(root.get_id());
}

TEST_CASE("an unchanged hierarchy does not rewrite derived matrices")
{
    transform::InitInfo root_info{};
    transform::InitInfo child_info{};
    const game_entity::Entity root{create_entity(root_info)};
    const game_entity::Entity child{create_entity(child_info)};
    CHECK(game_entity::set_parent(child.get_id(), root.get_id(), transform::KeepWorld::no));
    transform::update_matrices();

    const u32 before{game_entity::world().component_version<transform::LocalToWorld>(child.get_id())};
    transform::update_matrices();
    const u32 after{game_entity::world().component_version<transform::LocalToWorld>(child.get_id())};

    CHECK(after == before);
    game_entity::remove(root.get_id());
}

TEST_CASE("the light culler sees a child that moved with its parent")
{
    transform::InitInfo root_info{};
    transform::InitInfo child_info{};
    const game_entity::Entity root{create_entity(root_info)};
    const game_entity::Entity child{create_entity(child_info)};
    CHECK(game_entity::set_parent(child.get_id(), root.get_id(), transform::KeepWorld::no));
    transform::update_matrices();
    root.set_position({1.f, 0.f, 0.f});
    transform::update_matrices();

    const game_entity::EntityId ids[]{child.get_id()};
    u8 flags[1]{};
    transform::get_updated_components_flags(ids, 1, flags);

    CHECK(flags[0] == transform::ComponentFlags::all);
    game_entity::remove(root.get_id());
}

TEST_CASE("the children's update runs on the job system")
{
    ScopedHierarchyJobPool pool{};
    constexpr u32 root_count{50};
    constexpr u32 children_per_root{10};
    std::vector<game_entity::Entity> roots;
    std::vector<game_entity::Entity> children;
    roots.reserve(root_count);
    children.reserve(root_count * children_per_root);

    for (u32 i{0}; i < root_count; ++i)
    {
        transform::InitInfo info{.position = {static_cast<f32>(i), 0.f, 0.f}};
        roots.emplace_back(create_entity(info));
    }
    for (u32 i{0}; i < root_count; ++i)
    {
        for (u32 j{0}; j < children_per_root; ++j)
        {
            transform::InitInfo info{.position = {static_cast<f32>(j), 1.f, 0.f}};
            children.emplace_back(create_entity(info));
            CHECK(game_entity::set_parent(children.back().get_id(), roots[i].get_id(), transform::KeepWorld::no));
        }
    }
    transform::update_matrices();

    for (game_entity::Entity &root : roots)
    {
        root.set_position({root.local_position().x + 100.f, 0.f, 0.f});
    }
    transform::update_matrices();

    for (u32 i{0}; i < root_count; ++i)
    {
        for (u32 j{0}; j < children_per_root; ++j)
        {
            const math::v3 position{world_position(children[i * children_per_root + j])};
            CHECK(is_near(position.x, static_cast<f32>(i) + 100.f + static_cast<f32>(j)));
            CHECK(is_near(position.y, 1.f));
        }
    }
    for (game_entity::Entity &root : roots)
    {
        game_entity::remove(root.get_id());
    }
}

TEST_CASE("benchmark: 10000 moving entities" * doctest::skip())
{
    ScopedHierarchyJobPool pool{};
    const auto benchmark_shape = [](const u32 shape) -> double
    {
        std::vector<game_entity::Entity> roots;
        if (shape == 0)
        {
            roots.reserve(10'000);
            for (u32 i{0}; i < 10'000; ++i)
            {
                transform::InitInfo info{};
                roots.emplace_back(create_entity(info));
            }
        }
        else if (shape == 1)
        {
            roots.reserve(1'000);
            for (u32 i{0}; i < 1'000; ++i)
            {
                transform::InitInfo info{};
                roots.emplace_back(create_entity(info));
                for (u32 j{0}; j < 9; ++j)
                {
                    transform::InitInfo child_info{};
                    const game_entity::Entity child{create_entity(child_info)};
                    CHECK(game_entity::set_parent(child.get_id(), roots.back().get_id(), transform::KeepWorld::no));
                }
            }
        }
        else
        {
            roots.reserve(625);
            for (u32 i{0}; i < 625; ++i)
            {
                transform::InitInfo info{};
                roots.emplace_back(create_entity(info));
                game_entity::Entity parent{roots.back()};
                for (u32 depth{1}; depth < 16; ++depth)
                {
                    transform::InitInfo child_info{};
                    const game_entity::Entity child{create_entity(child_info)};
                    CHECK(game_entity::set_parent(child.get_id(), parent.get_id(), transform::KeepWorld::no));
                    parent = child;
                }
            }
        }

        transform::update_matrices();
        std::vector<double> samples;
        samples.reserve(30);
        for (u32 frame_index{0}; frame_index < 35; ++frame_index)
        {
            const auto start{std::chrono::steady_clock::now()};
            for (game_entity::Entity &root : roots)
            {
                root.set_position({root.local_position().x + 1.f, 0.f, 0.f});
            }
            transform::update_matrices();
            const auto end{std::chrono::steady_clock::now()};
            if (frame_index >= 5)
            {
                samples.emplace_back(std::chrono::duration<double, std::milli>(end - start).count());
            }
        }
        std::sort(samples.begin(), samples.end());
        const double median{samples[samples.size() / 2]};
        for (const game_entity::Entity root : roots)
        {
            game_entity::remove(root.get_id());
        }
        return median;
    };

    const double flat_median{benchmark_shape(0)};
    const double wide_median{benchmark_shape(1)};
    const double deep_median{benchmark_shape(2)};

    std::vector<game_entity::Entity> small_world;
    std::vector<game_entity::Entity> large_world;
    small_world.reserve(1'000);
    large_world.reserve(99'000);
    for (u32 i{0}; i < 1'000; ++i)
    {
        transform::InitInfo info{};
        small_world.emplace_back(create_entity(info));
    }
    const auto time_writes = [](std::vector<game_entity::Entity> &entities) -> double
    {
        constexpr u32 repetitions{10};
        const auto start{std::chrono::steady_clock::now()};
        for (u32 repetition{0}; repetition < repetitions; ++repetition)
        {
            for (game_entity::Entity &entity : entities)
            {
                entity.set_position({entity.local_position().x + 1.f, 0.f, 0.f});
            }
        }
        const auto end{std::chrono::steady_clock::now()};
        const double calls{static_cast<double>(repetitions) * static_cast<double>(entities.size())};
        return std::chrono::duration<double, std::nano>(end - start).count() / calls;
    };
    const double per_call_small{time_writes(small_world)};
    for (u32 i{0}; i < 99'000; ++i)
    {
        transform::InitInfo info{};
        large_world.emplace_back(create_entity(info));
    }
    const double per_call_large{time_writes(small_world)};
    CHECK(per_call_large < 3.0 * per_call_small);
    MESSAGE(
        "hierarchy median ms: flat " << flat_median << ", wide " << wide_median << ", deep " << deep_median
                                     << "; set_position ns/call: 1k entities " << per_call_small << ", 100k entities "
                                     << per_call_large);

    for (const game_entity::Entity entity : small_world)
    {
        game_entity::remove(entity.get_id());
    }
    for (const game_entity::Entity entity : large_world)
    {
        game_entity::remove(entity.get_id());
    }
}

TEST_SUITE_END();
