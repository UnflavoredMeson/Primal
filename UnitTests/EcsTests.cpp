// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#ifdef _MSC_VER
#pragma warning(disable : 4530)
#endif

#include "ECS/Ecs.h"
#include "EcsTestTypes.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

import primal.jobs;

TEST_SUITE_BEGIN("ecs");

namespace ecs_tests
{

struct Position
{
    f32 x;
    f32 y;
    f32 z;
};

struct Velocity
{
    f32 x;
    f32 y;
    f32 z;
};

struct Acceleration
{
    f32 x;
    f32 y;
    f32 z;
};

struct Big
{
    std::array<u8, 64> bytes;
};

struct Huge
{
    std::array<u8, 8000> bytes;
};

struct ConcurrentA
{
    u32 value;
};

struct ConcurrentB
{
    u32 value;
};

struct ConcurrentC
{
    u32 value;
};

struct ConcurrentD
{
    u32 value;
};

}

namespace
{

class ScopedEcsJobPool
{
  public:
    explicit ScopedEcsJobPool(const u32 worker_count = 2)
    {
        if (!primal::jobs::initialize(worker_count))
        {
            throw std::runtime_error{"Could not initialize the job system."};
        }
    }

    ~ScopedEcsJobPool()
    {
        primal::jobs::shutdown();
    }

    ScopedEcsJobPool(const ScopedEcsJobPool &) = delete;
    auto operator=(const ScopedEcsJobPool &) -> ScopedEcsJobPool & = delete;
    ScopedEcsJobPool(ScopedEcsJobPool &&) = delete;
    auto operator=(ScopedEcsJobPool &&) -> ScopedEcsJobPool & = delete;
};

}

TEST_CASE("a component type has one id, const or not")
{
    const u32 position{primal::ecs::component_id<ecs_tests::Position>()};
    CHECK(position < primal::ecs::max_component_types);
    CHECK(primal::ecs::component_id<const ecs_tests::Position>() == position);
    CHECK(primal::ecs::component_id<ecs_tests::Velocity>() != position);
    CHECK(primal::ecs::detail::component_info(position).size == sizeof(ecs_tests::Position));
    CHECK(
        primal::ecs::component_mask<ecs_tests::Position, const ecs_tests::Velocity>() ==
        ((1ull << position) | (1ull << primal::ecs::component_id<ecs_tests::Velocity>())));
    CHECK(primal::ecs::write_mask<ecs_tests::Position, const ecs_tests::Velocity>() == (1ull << position));
}

TEST_CASE("component ids are given from several threads without duplicates")
{
    constexpr u32 thread_count{8};
    constexpr u32 component_count{4};
    std::array<std::array<u32, component_count>, thread_count> ids{};
    std::array<std::thread, thread_count> threads{};

    for (u32 thread_index{0}; thread_index < thread_count; ++thread_index)
    {
        threads[thread_index] = std::thread{[&ids, thread_index]
                                            {
                                                ids[thread_index] = {
                                                    primal::ecs::component_id<ecs_tests::ConcurrentA>(),
                                                    primal::ecs::component_id<ecs_tests::ConcurrentB>(),
                                                    primal::ecs::component_id<ecs_tests::ConcurrentC>(),
                                                    primal::ecs::component_id<ecs_tests::ConcurrentD>()};
                                            }};
    }

    for (auto &thread : threads)
    {
        thread.join();
    }

    for (u32 thread_index{1}; thread_index < thread_count; ++thread_index)
    {
        CHECK(ids[thread_index] == ids[0]);
    }
    CHECK(ids[0][0] != ids[0][1]);
    CHECK(ids[0][0] != ids[0][2]);
    CHECK(ids[0][0] != ids[0][3]);
    CHECK(ids[0][1] != ids[0][2]);
    CHECK(ids[0][1] != ids[0][3]);
    CHECK(ids[0][2] != ids[0][3]);
}

TEST_CASE("entities are created with their components and destroyed")
{
    primal::ecs::World world{};
    const primal::ecs::entity_id entity{
        world.create(ecs_tests::Position{1.f, 2.f, 3.f}, ecs_tests::Velocity{4.f, 5.f, 6.f})};

    CHECK(world.is_alive(entity));
    CHECK(world.get<ecs_tests::Position>(entity)->y == 2.f);
    CHECK(world.get<ecs_tests::Velocity>(entity)->z == 6.f);
    CHECK_FALSE(world.has<ecs_tests::Health>(entity));
    CHECK(world.get<ecs_tests::Health>(entity) == nullptr);
    CHECK(world.entity_count() == 1);
    CHECK(world.archetype_count() == 2);

    const primal::ecs::entity_id empty_entity{world.create()};
    CHECK(world.is_alive(empty_entity));
    CHECK(world.entity_count() == 2);
    world.destroy(entity);
    CHECK_FALSE(world.is_alive(entity));
    CHECK(world.entity_count() == 1);
}

TEST_CASE("adding and removing a component moves the entity to another archetype")
{
    primal::ecs::World world{};
    const auto a{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};
    const auto b{world.create(ecs_tests::Position{2.f, 0.f, 0.f})};
    const auto c{world.create(ecs_tests::Position{3.f, 0.f, 0.f})};

    world.add<ecs_tests::Health>(b, ecs_tests::Health{7});
    CHECK(world.get<ecs_tests::Position>(b)->x == 2.f);
    CHECK(world.get<ecs_tests::Health>(b)->value == 7);
    CHECK(world.get<ecs_tests::Position>(a)->x == 1.f);
    CHECK(world.get<ecs_tests::Position>(c)->x == 3.f);

    world.remove<ecs_tests::Position>(b);
    CHECK_FALSE(world.has<ecs_tests::Position>(b));
    CHECK(world.get<ecs_tests::Health>(b)->value == 7);
    CHECK(world.archetype_count() == 4);
}

TEST_CASE("adding an existing component overwrites in place and removing an absent component is a no-op")
{
    primal::ecs::World world{};
    const auto entity{world.create(ecs_tests::Position{1.f, 2.f, 3.f}, ecs_tests::Health{1})};
    const u32 archetypes{world.archetype_count()};

    world.add<ecs_tests::Health>(entity, ecs_tests::Health{9});
    CHECK(world.get<ecs_tests::Health>(entity)->value == 9);
    CHECK(world.get<ecs_tests::Position>(entity)->x == 1.f);
    CHECK(world.archetype_count() == archetypes);

    world.remove<ecs_tests::Velocity>(entity);
    CHECK(world.is_alive(entity));
    CHECK(world.get<ecs_tests::Health>(entity)->value == 9);
    CHECK(world.get<ecs_tests::Position>(entity)->x == 1.f);
}

TEST_CASE("removing rows across chunks keeps every other entity's data")
{
    primal::ecs::World world{};
    constexpr u32 entity_count{2000};
    constexpr u32 chunk_capacity{226};
    std::vector<primal::ecs::entity_id> entities{};
    entities.reserve(entity_count);
    std::vector<bool> alive(entity_count, true);

    for (u32 i{0}; i < entity_count; ++i)
    {
        ecs_tests::Big big{};
        big.bytes.fill(static_cast<u8>(i & 0xff));
        entities.emplace_back(world.create(big, ecs_tests::Health{static_cast<s32>(i)}));
    }

    const u32 initial_chunks{world.chunk_count()};
    CHECK(initial_chunks == 9);
    const auto check_entities = [&world, &entities, &alive]
    {
        for (u32 i{0}; i < entities.size(); ++i)
        {
            if (!alive[i])
            {
                continue;
            }
            CHECK(world.is_alive(entities[i]));
            CHECK(world.get<ecs_tests::Health>(entities[i])->value == static_cast<s32>(i));
            const auto *big{world.get<ecs_tests::Big>(entities[i])};
            CHECK(big->bytes.front() == static_cast<u8>(i & 0xff));
            CHECK(big->bytes.back() == static_cast<u8>(i & 0xff));
        }
    };
    const auto destroy = [&world, &entities, &alive, &check_entities](const u32 index)
    {
        world.destroy(entities[index]);
        alive[index] = false;
        check_entities();
    };

    destroy(0);
    destroy(chunk_capacity / 2);
    destroy(entity_count - 1);
    for (u32 i{entity_count - 2}; i >= entity_count - chunk_capacity; --i)
    {
        destroy(i);
    }

    CHECK(world.chunk_count() == initial_chunks - 1);
    for (u32 i{0}; i < 2 + chunk_capacity; ++i)
    {
        ecs_tests::Big big{};
        big.bytes.fill(static_cast<u8>(i & 0xff));
        static_cast<void>(world.create(big, ecs_tests::Health{static_cast<s32>(i)}));
    }
    CHECK(world.chunk_count() == initial_chunks);
}

TEST_CASE("an entity index is reused with a new generation")
{
    primal::ecs::World world{};
    const auto old_entity{world.create()};
    world.destroy(old_entity);

    for (u32 i{0}; i < primal::id::min_deleted_elements; ++i)
    {
        const auto entity{world.create()};
        world.destroy(entity);
    }

    const auto new_entity{world.create()};
    CHECK(primal::id::index(new_entity) == primal::id::index(old_entity));
    CHECK(primal::id::generation(new_entity) == 1);
    CHECK_FALSE(world.is_alive(old_entity));
    CHECK(world.is_alive(new_entity));
}

TEST_CASE("a large component still fits a chunk")
{
    primal::ecs::World world{};
    ecs_tests::Huge huge{};
    huge.bytes[0] = 17;
    huge.bytes[7999] = 29;

    const auto first{world.create(huge)};
    const auto second{world.create(huge)};
    const auto third{world.create(huge)};
    CHECK(world.get<ecs_tests::Huge>(first)->bytes[0] == 17);
    CHECK(world.get<ecs_tests::Huge>(second)->bytes[7999] == 29);
    CHECK(world.get<ecs_tests::Huge>(third)->bytes[0] == 17);
    CHECK(world.chunk_count() == 2);
}

TEST_CASE("a query visits every matching archetype and excludes requested components")
{
    primal::ecs::World world{};
    std::vector<primal::ecs::entity_id> entities{};
    for (u32 i{0}; i < 10; ++i)
    {
        entities.emplace_back(world.create(ecs_tests::Position{static_cast<f32>(i), 0.f, 0.f}));
    }
    for (u32 i{0}; i < 5; ++i)
    {
        entities.emplace_back(
            world.create(ecs_tests::Position{static_cast<f32>(i + 10), 0.f, 0.f}, ecs_tests::Velocity{1.f, 0.f, 0.f}));
    }

    u32 all_positions{0};
    world.each<ecs_tests::Position>(
        [&all_positions](const auto, ecs_tests::Position &position)
        {
            ++all_positions;
            position.x += 1.f;
        });
    CHECK(all_positions == 15);

    u32 with_velocity{0};
    world.each<ecs_tests::Position, const ecs_tests::Velocity>(
        [&with_velocity](const auto, ecs_tests::Position &, const ecs_tests::Velocity &) { ++with_velocity; });
    CHECK(with_velocity == 5);

    u32 without_velocity{0};
    world.each<ecs_tests::Position>(
        [&without_velocity](const auto, ecs_tests::Position &) { ++without_velocity; },
        primal::ecs::component_mask<ecs_tests::Velocity>());
    CHECK(without_velocity == 10);
    for (u32 i{0}; i < entities.size(); ++i)
    {
        CHECK(world.get<ecs_tests::Position>(entities[i])->x == static_cast<f32>(i + 1));
    }
}

TEST_CASE("a query sees archetypes created after its first use")
{
    primal::ecs::World world{};
    world.create(ecs_tests::Position{1.f, 0.f, 0.f});

    u32 visits{0};
    world.each<ecs_tests::Position>([&visits](const auto, ecs_tests::Position &) { ++visits; });
    CHECK(visits == 1);

    world.create(ecs_tests::Position{2.f, 0.f, 0.f}, ecs_tests::Health{5});
    visits = 0;
    world.each<ecs_tests::Position>([&visits](const auto, ecs_tests::Position &) { ++visits; });
    CHECK(visits == 2);
}

TEST_CASE("writes mark only the written component array's version")
{
    primal::ecs::World world{};
    const auto first{world.create(ecs_tests::Position{1.f, 0.f, 0.f}, ecs_tests::Velocity{2.f, 0.f, 0.f})};
    const auto second{world.create(ecs_tests::Position{3.f, 0.f, 0.f}, ecs_tests::Health{4})};
    const u32 before{world.version()};
    world.end_frame();

    world.write<ecs_tests::Position>(first)->x = 9.f;
    CHECK(world.component_version<ecs_tests::Position>(first) > before);
    CHECK(world.component_version<ecs_tests::Velocity>(first) == before);
    CHECK(world.component_version<ecs_tests::Position>(second) == before);
    CHECK(world.frame_version() <= world.component_version<ecs_tests::Position>(first));
}

TEST_CASE("write_unmarked does not change the chunk version")
{
    primal::ecs::World world{};
    const auto entity{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};
    const u32 before{world.component_version<ecs_tests::Position>(entity)};

    world.advance_version();
    world.write_unmarked<ecs_tests::Position>(entity)->x = 9.f;

    CHECK(world.get<ecs_tests::Position>(entity)->x == 9.f);
    CHECK(world.component_version<ecs_tests::Position>(entity) == before);
}

TEST_CASE("mark_written sets the chunk version")
{
    primal::ecs::World world{};
    const auto entity{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};
    world.advance_version();

    world.mark_written<ecs_tests::Position>(entity);

    CHECK(world.component_version<ecs_tests::Position>(entity) == world.version());
}

TEST_CASE("advance_version makes later writes newer")
{
    primal::ecs::World world{};
    const auto entity{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};
    const u32 before{world.version()};

    world.advance_version();
    world.write<ecs_tests::Position>(entity)->x = 9.f;

    CHECK(world.component_version<ecs_tests::Position>(entity) > before);
}

TEST_CASE("unmarked writes safely ignore dead entities and missing components")
{
    primal::ecs::World world{};
    const primal::ecs::entity_id entity{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};

    CHECK(world.write_unmarked<ecs_tests::Velocity>(entity) == nullptr);
    world.mark_written<ecs_tests::Velocity>(entity);
    CHECK(world.component_version<ecs_tests::Velocity>(entity) == 0);

    world.destroy(entity);
    CHECK(world.write_unmarked<ecs_tests::Position>(entity) == nullptr);
    world.mark_written<ecs_tests::Position>(entity);
    CHECK(world.component_version<ecs_tests::Position>(entity) == 0);
}

TEST_CASE("changed reports writes after a version for the written chunk only")
{
    primal::ecs::World world{};
    std::vector<primal::ecs::entity_id> entities{};
    for (u32 i{0}; i < 1100; ++i)
    {
        entities.emplace_back(world.create(ecs_tests::Position{static_cast<f32>(i), 0.f, 0.f}));
    }
    const u32 since{world.version()};
    world.end_frame();
    world.write<ecs_tests::Position>(entities.front())->x += 1.f;

    u32 changed_chunks{0};
    u32 total_chunks{0};
    world.each_chunk<const ecs_tests::Position>(
        [&](const primal::ecs::ChunkView &view)
        {
            ++total_chunks;
            changed_chunks += view.changed<ecs_tests::Position>() ? 1u : 0u;
        },
        0,
        since);
    CHECK(total_chunks == world.chunk_count());
    CHECK(changed_chunks == 1);

    u32 changed_since_zero{0};
    world.each_chunk<const ecs_tests::Position>(
        [&](const primal::ecs::ChunkView &view)
        { changed_since_zero += view.changed<ecs_tests::Position>() ? 1u : 0u; });
    CHECK(changed_since_zero == world.chunk_count());
}

TEST_CASE("parallel_each_chunk visits every chunk once on the job system")
{
    ScopedEcsJobPool pool{};
    primal::ecs::World world{};
    std::vector<primal::ecs::entity_id> entities{};
    constexpr u32 entity_count{20000};
    entities.reserve(entity_count);
    for (u32 i{0}; i < entity_count; ++i)
    {
        entities.emplace_back(world.create(ecs_tests::Position{}, ecs_tests::Velocity{2.f, 0.f, 0.f}));
    }

    std::atomic<u32> visited_chunks{0};
    world.parallel_each_chunk<ecs_tests::Position, const ecs_tests::Velocity>(
        [&visited_chunks](const primal::ecs::ChunkView &view)
        {
            auto *positions{view.write<ecs_tests::Position>()};
            const auto *velocities{view.read<const ecs_tests::Velocity>()};
            for (u32 row{0}; row < view.count(); ++row)
            {
                positions[row].x += velocities[row].x;
            }
            visited_chunks.fetch_add(1, std::memory_order_relaxed);
        });

    CHECK(visited_chunks.load(std::memory_order_relaxed) == world.chunk_count());
    for (const auto entity : entities)
    {
        CHECK(world.get<ecs_tests::Position>(entity)->x == 2.f);
    }
}

TEST_CASE("queued changes wait for apply_commands")
{
    primal::ecs::World world{};
    const auto entity{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};

    world.queue_add<ecs_tests::Health>(entity, ecs_tests::Health{5});
    world.queue_remove<ecs_tests::Position>(entity);
    CHECK_FALSE(world.has<ecs_tests::Health>(entity));
    CHECK(world.has<ecs_tests::Position>(entity));
    world.apply_commands();
    CHECK(world.get<ecs_tests::Health>(entity)->value == 5);
    CHECK_FALSE(world.has<ecs_tests::Position>(entity));

    world.queue_destroy(entity);
    CHECK(world.is_alive(entity));
    world.apply_commands();
    CHECK_FALSE(world.is_alive(entity));
}

TEST_CASE("commands from jobs and external threads apply at the sync point")
{
    primal::ecs::World world{};
    constexpr u32 entity_count{10000};
    std::vector<primal::ecs::entity_id> entities{};
    entities.reserve(entity_count);
    for (u32 i{0}; i < entity_count; ++i)
    {
        entities.emplace_back(world.create(ecs_tests::Position{static_cast<f32>(i), 0.f, 0.f}));
    }

    ScopedEcsJobPool pool{};
    primal::jobs::parallel_for(
        entity_count,
        64,
        [&world, &entities](const u32 begin, const u32 end)
        {
            for (u32 i{begin}; i < end; ++i)
            {
                world.queue_add<ecs_tests::Health>(entities[i], ecs_tests::Health{static_cast<s32>(i)});
            }
        });
    for (const auto entity : entities)
    {
        CHECK_FALSE(world.has<ecs_tests::Health>(entity));
    }

    std::thread external_thread{
        [&world, &entities]
        { world.queue_add<ecs_tests::Velocity>(entities.front(), ecs_tests::Velocity{9.f, 0.f, 0.f}); }};
    external_thread.join();
    world.apply_commands();

    for (u32 i{0}; i < entity_count; ++i)
    {
        CHECK(world.get<ecs_tests::Health>(entities[i])->value == static_cast<s32>(i));
    }
    CHECK(world.get<ecs_tests::Velocity>(entities.front())->x == 9.f);
}

TEST_CASE("commands for destroyed or stale entity generations are skipped")
{
    {
        primal::ecs::World world{};
        const auto entity{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};
        world.queue_destroy(entity);
        world.queue_add<ecs_tests::Health>(entity, ecs_tests::Health{1});
        world.apply_commands();
        CHECK_FALSE(world.is_alive(entity));
    }

    {
        primal::ecs::World world{};
        const auto old_entity{world.create(ecs_tests::Position{1.f, 0.f, 0.f})};
        world.destroy(old_entity);
        for (u32 i{0}; i < primal::id::min_deleted_elements; ++i)
        {
            const auto entity{world.create()};
            world.destroy(entity);
        }
        const auto new_entity{world.create(ecs_tests::Position{2.f, 0.f, 0.f})};
        REQUIRE(primal::id::index(new_entity) == primal::id::index(old_entity));
        world.queue_add<ecs_tests::Health>(old_entity, ecs_tests::Health{1});
        world.apply_commands();
        CHECK_FALSE(world.has<ecs_tests::Health>(new_entity));
    }
}

TEST_CASE("systems that conflict get later steps")
{
    primal::ecs::World world{};
    const auto noop = [](const primal::ecs::ChunkView &) {};
    world.add_system<ecs_tests::Position, const ecs_tests::Velocity>("a", 1, noop);
    world.add_system<const ecs_tests::Position>("b", 1, noop);
    world.add_system<ecs_tests::Velocity>("c", 1, noop);
    world.add_system<const ecs_tests::Health>("d", 1, noop);
    world.add_system<ecs_tests::Position>("e", 1, noop);
    const std::vector<u32> expected{0, 1, 1, 0, 2};
    CHECK(world.system_steps(1) == expected);

    world.add_system<const ecs_tests::Position>("reader one", 2, noop);
    world.add_system<const ecs_tests::Position>("reader two", 2, noop);
    const std::vector<u32> reader_steps{0, 0};
    CHECK(world.system_steps(2) == reader_steps);
    CHECK(world.system_steps(99).empty());
}

TEST_CASE("two systems writing the same component never overlap")
{
    ScopedEcsJobPool pool{};
    primal::ecs::World world{};
    constexpr u32 entity_count{50000};
    for (u32 i{0}; i < entity_count; ++i)
    {
        world.create(ecs_tests::Position{});
    }

    std::array<u32, 2> active_callbacks{};
    u32 active_systems{0};
    u32 max_seen{0};
    std::mutex active_mutex{};
    std::array<std::atomic<u32>, 2> visits{};
    const auto make_system =
        [&active_callbacks, &active_systems, &active_mutex, &max_seen](std::atomic<u32> &system_visits, const u32 id)
    {
        return [&active_callbacks, &active_systems, &active_mutex, &max_seen, &system_visits, id](
                   const primal::ecs::ChunkView &view)
        {
            {
                const std::scoped_lock lock{active_mutex};
                if (active_callbacks[id]++ == 0)
                {
                    ++active_systems;
                    max_seen = std::max(max_seen, active_systems);
                }
            }
            static_cast<void>(view.write<ecs_tests::Position>());
            system_visits.fetch_add(1, std::memory_order_relaxed);
            std::this_thread::sleep_for(std::chrono::microseconds{2});
            {
                const std::scoped_lock lock{active_mutex};
                if (--active_callbacks[id] == 0)
                {
                    --active_systems;
                }
            }
        };
    };
    world.add_system<ecs_tests::Position>("first writer", 3, make_system(visits[0], 0));
    world.add_system<ecs_tests::Position>("second writer", 3, make_system(visits[1], 1));

    const u32 chunks{world.chunk_count()};
    constexpr u32 run_count{20};
    for (u32 i{0}; i < run_count; ++i)
    {
        world.run_systems(3);
    }

    CHECK(max_seen == 1);
    CHECK(visits[0].load(std::memory_order_relaxed) == run_count * chunks);
    CHECK(visits[1].load(std::memory_order_relaxed) == run_count * chunks);
}

TEST_CASE("a system sees only chunks changed since its last run")
{
    ScopedEcsJobPool pool{};
    primal::ecs::World world{};
    std::vector<primal::ecs::entity_id> entities{};
    constexpr u32 entity_count{3000};
    entities.reserve(entity_count);
    for (u32 i{0}; i < entity_count; ++i)
    {
        entities.emplace_back(world.create(ecs_tests::Position{static_cast<f32>(i), 0.f, 0.f}, ecs_tests::Velocity{}));
    }

    std::atomic<u32> computed_chunks{0};
    world.add_system<const ecs_tests::Position, ecs_tests::Velocity>(
        "derive",
        4,
        [&computed_chunks](const primal::ecs::ChunkView &view)
        {
            if (!view.changed<const ecs_tests::Position>())
            {
                return;
            }
            const auto *positions{view.read<const ecs_tests::Position>()};
            auto *velocities{view.write<ecs_tests::Velocity>()};
            for (u32 row{0}; row < view.count(); ++row)
            {
                velocities[row].x = positions[row].x * 2.f;
            }
            computed_chunks.fetch_add(1, std::memory_order_relaxed);
        });

    const u32 chunks{world.chunk_count()};
    world.run_systems(4);
    CHECK(computed_chunks.exchange(0, std::memory_order_relaxed) == chunks);
    world.run_systems(4);
    CHECK(computed_chunks.exchange(0, std::memory_order_relaxed) == 0);

    world.write<ecs_tests::Position>(entities.front())->x = 99.f;
    world.run_systems(4);
    CHECK(computed_chunks.load(std::memory_order_relaxed) == 1);
    CHECK(world.get<ecs_tests::Velocity>(entities.front())->x == 198.f);
}

TEST_CASE("a later system step sees writes from an earlier step")
{
    ScopedEcsJobPool pool{};
    primal::ecs::World world{};
    constexpr u32 entity_count{3000};
    for (u32 i{0}; i < entity_count; ++i)
    {
        world.create(ecs_tests::Position{});
    }

    std::atomic<u32> changed_chunks{0};
    world.add_system<ecs_tests::Position>(
        "write",
        6,
        [](const primal::ecs::ChunkView &view)
        {
            auto *positions{view.write<ecs_tests::Position>()};
            for (u32 row{0}; row < view.count(); ++row)
            {
                positions[row].x = 1.f;
            }
        });
    world.add_system<const ecs_tests::Position>(
        "observe",
        6,
        [&changed_chunks](const primal::ecs::ChunkView &view)
        {
            if (view.changed<const ecs_tests::Position>())
            {
                changed_chunks.fetch_add(1, std::memory_order_relaxed);
            }
        });

    world.run_systems(6);
    CHECK(changed_chunks.load(std::memory_order_relaxed) == world.chunk_count());
}

TEST_CASE("structural changes from a system are queued")
{
    ScopedEcsJobPool pool{};
    primal::ecs::World world{};
    constexpr u32 entity_count{3000};
    for (u32 i{0}; i < entity_count; ++i)
    {
        world.create(ecs_tests::Position{});
    }

    world.add_system<const ecs_tests::Position>(
        "add health",
        7,
        [&world](const primal::ecs::ChunkView &view)
        {
            const auto *entities{view.entities()};
            for (u32 row{0}; row < view.count(); ++row)
            {
                world.queue_add<ecs_tests::Health>(entities[row], ecs_tests::Health{1});
            }
        });
    world.run_systems(7);
    for (u32 index{0}; index < entity_count; ++index)
    {
        CHECK_FALSE(world.has<ecs_tests::Health>(index));
    }
    world.apply_commands();
    for (u32 index{0}; index < entity_count; ++index)
    {
        CHECK(world.has<ecs_tests::Health>(index));
    }
}

TEST_CASE("benchmark: iterate 100000 entities with three components" * doctest::skip())
{
    using clock = std::chrono::steady_clock;
    constexpr u32 entity_count{100'000};
    constexpr u32 warmup_rounds{5};
    constexpr u32 measured_rounds{30};
    constexpr f32 dt{1.f / 60.f};
    primal::ecs::World world{};

    const auto creation_start{clock::now()};
    for (u32 i{0}; i < entity_count; ++i)
    {
        world.create(
            ecs_tests::Position{static_cast<f32>(i), 0.f, 0.f},
            ecs_tests::Velocity{1.f, 2.f, 3.f},
            ecs_tests::Acceleration{0.1f, 0.2f, 0.3f});
    }
    const auto creation_time{std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - creation_start)};

    ScopedEcsJobPool pool{u32_invalid_id};
    const auto integrate = [](ecs_tests::Position &position,
                              const ecs_tests::Velocity &velocity,
                              const ecs_tests::Acceleration &acceleration)
    {
        position.x += (velocity.x + acceleration.x * dt) * dt;
        position.y += (velocity.y + acceleration.y * dt) * dt;
        position.z += (velocity.z + acceleration.z * dt) * dt;
    };
    const auto reset_positions = [&world]
    {
        world.each<ecs_tests::Position>(
            [](const auto entity, ecs_tests::Position &position)
            {
                position.x = static_cast<f32>(entity);
                position.y = 0.f;
                position.z = 0.f;
            });
    };
    const auto checksum = [&world]
    {
        double sum{0.0};
        world.each<const ecs_tests::Position>([&sum](const auto, const ecs_tests::Position &position)
                                              { sum += static_cast<double>(position.x); });
        return sum;
    };
    const auto measure = [](auto &&run)
    {
        for (u32 round{0}; round < warmup_rounds; ++round)
        {
            run();
        }

        std::array<u64, measured_rounds> samples{};
        for (u32 round{0}; round < measured_rounds; ++round)
        {
            const auto start{clock::now()};
            run();
            samples[round] =
                static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - start).count());
        }
        std::sort(samples.begin(), samples.end());
        return samples;
    };

    const auto serial_iteration = [&world, &integrate]
    {
        world.each<ecs_tests::Position, const ecs_tests::Velocity, const ecs_tests::Acceleration>(
            [&integrate](
                const auto,
                ecs_tests::Position &position,
                const ecs_tests::Velocity &velocity,
                const ecs_tests::Acceleration &acceleration) { integrate(position, velocity, acceleration); });
    };
    const auto parallel_iteration = [&world, &integrate]
    {
        world.parallel_each_chunk<ecs_tests::Position, const ecs_tests::Velocity, const ecs_tests::Acceleration>(
            [&integrate](const primal::ecs::ChunkView &view)
            {
                auto *positions{view.write<ecs_tests::Position>()};
                const auto *velocities{view.read<const ecs_tests::Velocity>()};
                const auto *accelerations{view.read<const ecs_tests::Acceleration>()};
                for (u32 row{0}; row < view.count(); ++row)
                {
                    integrate(positions[row], velocities[row], accelerations[row]);
                }
            });
    };
    static_cast<void>(world.add_system<ecs_tests::Position, const ecs_tests::Velocity, const ecs_tests::Acceleration>(
        "benchmark",
        1,
        [&integrate](const primal::ecs::ChunkView &view)
        {
            auto *positions{view.write<ecs_tests::Position>()};
            const auto *velocities{view.read<const ecs_tests::Velocity>()};
            const auto *accelerations{view.read<const ecs_tests::Acceleration>()};
            for (u32 row{0}; row < view.count(); ++row)
            {
                integrate(positions[row], velocities[row], accelerations[row]);
            }
        }));
    const auto system_iteration = [&world] { world.run_systems(1); };

    reset_positions();
    const auto serial_times{measure(serial_iteration)};
    const double serial_checksum{checksum()};
    reset_positions();
    const auto parallel_times{measure(parallel_iteration)};
    const double parallel_checksum{checksum()};
    reset_positions();
    const auto system_times{measure(system_iteration)};
    const double system_checksum{checksum()};

    MESSAGE("Creation time: " << creation_time.count() << " us");
    MESSAGE("each median: " << (serial_times[14] + serial_times[15]) / 2 << " us");
    MESSAGE("parallel_each_chunk median: " << (parallel_times[14] + parallel_times[15]) / 2 << " us");
    MESSAGE("run_systems median: " << (system_times[14] + system_times[15]) / 2 << " us");
    CHECK(std::isfinite(serial_checksum));
    CHECK(serial_checksum == parallel_checksum);
    CHECK(serial_checksum == system_checksum);
}

TEST_SUITE_END();
