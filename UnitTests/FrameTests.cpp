// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../Engine/Components/Entity.h"
#include "../Engine/Components/Script.h"
#include "../Engine/Components/Transform.h"
#include "EcsTestTypes.h"

#include <doctest.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <vector>

import primal.frame;
import primal.jobs;

TEST_SUITE_BEGIN("frame");

namespace
{

struct LifecycleState
{
    primal::game_entity::EntityId entity_id{};
    unsigned begin_play_calls{0};
    unsigned update_calls{0};
    unsigned end_play_calls{0};
    bool created_callback_called{false};
    bool transform_update_visible{false};
    bool entity_alive_in_end_play{false};
    bool end_play_in_sync{false};
};

LifecycleState *active_lifecycle_state{};

class LifecycleScript final : public primal::script::EntityScript
{
  public:
    explicit LifecycleScript(const primal::game_entity::Entity entity)
        : primal::script::EntityScript{entity}
        , _state{active_lifecycle_state}
    {
        assert(_state);
    }

    auto begin_play() -> void override
    {
        ++_state->begin_play_calls;
    }

    auto update([[maybe_unused]] const f32 dt) -> void override
    {
        ++_state->update_calls;
        set_position({.x = 17.f, .y = 23.f, .z = 31.f});
    }

    auto end_play() -> void override
    {
        ++_state->end_play_calls;
        _state->entity_alive_in_end_play = primal::game_entity::is_alive(get_id());
        _state->end_play_in_sync = primal::frame::phase() == primal::frame::Phase::sync;
    }

  private:
    LifecycleState *_state;
};

auto create_lifecycle_script(primal::game_entity::Entity entity) -> std::unique_ptr<primal::script::EntityScript>
{
    return std::make_unique<LifecycleScript>(entity);
}

auto on_entity_created(primal::game_entity::Entity entity, void *user_data) -> void
{
    auto &state{*static_cast<LifecycleState *>(user_data)};
    state.entity_id = entity.get_id();
    state.created_callback_called = true;
}

struct ConcurrentCreationState
{
    std::vector<primal::game_entity::EntityId> entity_ids;
    bool callbacks_in_sync{true};
};

auto on_concurrent_entity_created(primal::game_entity::Entity entity, void *user_data) -> void
{
    auto &state{*static_cast<ConcurrentCreationState *>(user_data)};
    state.entity_ids.push_back(entity.get_id());
    state.callbacks_in_sync = state.callbacks_in_sync && primal::frame::phase() == primal::frame::Phase::sync;
}

class ScopedLifecycleState
{
  public:
    explicit ScopedLifecycleState(LifecycleState &state)
        : _previous{active_lifecycle_state}
    {
        active_lifecycle_state = &state;
    }

    ~ScopedLifecycleState()
    {
        active_lifecycle_state = _previous;
    }

    ScopedLifecycleState(const ScopedLifecycleState &) = delete;
    auto operator=(const ScopedLifecycleState &) -> ScopedLifecycleState & = delete;
    ScopedLifecycleState(ScopedLifecycleState &&) = delete;
    auto operator=(ScopedLifecycleState &&) -> ScopedLifecycleState & = delete;

  private:
    LifecycleState *_previous;
};

class ScopedJobPool
{
  public:
    ScopedJobPool()
    {
        if (!primal::jobs::initialize(2))
        {
            throw std::runtime_error{"Could not initialize the job system."};
        }
    }

    ~ScopedJobPool()
    {
        primal::jobs::shutdown();
    }

    ScopedJobPool(const ScopedJobPool &) = delete;
    auto operator=(const ScopedJobPool &) -> ScopedJobPool & = delete;
    ScopedJobPool(ScopedJobPool &&) = delete;
    auto operator=(ScopedJobPool &&) -> ScopedJobPool & = delete;
};

auto create_test_entity_info(primal::transform::InitInfo &transform_info, primal::script::InitInfo &script_info)
    -> primal::game_entity::EntityInfo
{
    transform_info.rotation[3] = 1.f;
    script_info.script_creator = &create_lifecycle_script;
    return {.transform = &transform_info, .script = &script_info};
}

}

TEST_CASE("queued entity creation and removal follow frame lifecycle phases")
{
    LifecycleState state{};
    ScopedLifecycleState scoped_state{state};
    primal::transform::InitInfo transform_info{};
    primal::script::InitInfo script_info{};
    const primal::game_entity::EntityInfo info{create_test_entity_info(transform_info, script_info)};

    primal::frame::run(
        0.f,
        [&state, info]
        {
            CHECK(primal::frame::phase() == primal::frame::Phase::render);
            primal::game_entity::queue_create(info, &on_entity_created, &state);
        });
    CHECK_FALSE(state.created_callback_called);
    CHECK(state.begin_play_calls == 0);

    primal::frame::run(
        0.f,
        [&state]
        {
            CHECK(primal::frame::phase() == primal::frame::Phase::render);
            CHECK(state.created_callback_called);
            CHECK(primal::game_entity::is_alive(state.entity_id));
            CHECK(state.begin_play_calls == 1);
            CHECK(state.update_calls == 1);
            primal::math::m4x4 world{};
            primal::math::m4x4 inverse_world{};
            primal::transform::get_transform_matrices(state.entity_id, world, inverse_world);
            state.transform_update_visible = world._41 == 17.f && world._42 == 23.f && world._43 == 31.f;
            primal::game_entity::queue_remove(state.entity_id);
        });
    CHECK(state.transform_update_visible);
    CHECK(primal::game_entity::is_alive(state.entity_id));
    CHECK(state.end_play_calls == 0);

    primal::frame::run(
        0.f,
        [&state]
        {
            CHECK(primal::frame::phase() == primal::frame::Phase::render);
            CHECK_FALSE(primal::game_entity::is_alive(state.entity_id));
            CHECK(state.begin_play_calls == 1);
            CHECK(state.update_calls == 1);
            CHECK(state.end_play_calls == 1);
        });
    CHECK(state.entity_alive_in_end_play);
    CHECK(state.end_play_in_sync);
    CHECK(state.begin_play_calls == 1);
    CHECK(state.end_play_calls == 1);
}

TEST_CASE("a script removed before its first frame does not receive end_play")
{
    LifecycleState state{};
    ScopedLifecycleState scoped_state{state};
    primal::transform::InitInfo transform_info{};
    primal::script::InitInfo script_info{};
    const primal::game_entity::EntityInfo info{create_test_entity_info(transform_info, script_info)};
    const primal::game_entity::Entity entity{primal::game_entity::create(info)};
    state.entity_id = entity.get_id();

    primal::game_entity::queue_remove(entity.get_id());
    primal::frame::run(
        0.f,
        [&state]
        {
            CHECK_FALSE(primal::game_entity::is_alive(state.entity_id));
            CHECK(state.begin_play_calls == 0);
            CHECK(state.end_play_calls == 0);
        });
    CHECK(state.begin_play_calls == 0);
    CHECK(state.end_play_calls == 0);
}

TEST_CASE("entity commands from jobs are deferred to the next sync point")
{
    ScopedJobPool pool{};
    constexpr u32 entity_count{128};
    ConcurrentCreationState state{};
    state.entity_ids.reserve(entity_count);
    primal::transform::InitInfo transform_info{};
    transform_info.rotation[3] = 1.f;
    const primal::game_entity::EntityInfo info{.transform = &transform_info};
    primal::jobs::Counter create_counter;

    for (u32 i{0}; i < entity_count; ++i)
    {
        primal::jobs::run(
            create_counter,
            [&state, info] { primal::game_entity::queue_create(info, &on_concurrent_entity_created, &state); },
            primal::jobs::Lane::background);
    }
    primal::jobs::wait(create_counter);
    CHECK(state.entity_ids.empty());

    primal::frame::run(
        0.f,
        [&state, entity_count]
        {
            CHECK(state.entity_ids.size() == entity_count);
            CHECK(state.callbacks_in_sync);
            CHECK(std::all_of(state.entity_ids.begin(), state.entity_ids.end(), primal::game_entity::is_alive));
        });
    CHECK(std::all_of(state.entity_ids.begin(), state.entity_ids.end(), primal::game_entity::is_alive));

    primal::jobs::Counter remove_counter;
    for (const primal::game_entity::EntityId entity_id : state.entity_ids)
    {
        primal::jobs::run(
            remove_counter,
            [entity_id] { primal::game_entity::queue_remove(entity_id); },
            primal::jobs::Lane::background);
    }
    primal::jobs::wait(remove_counter);
    CHECK(std::all_of(state.entity_ids.begin(), state.entity_ids.end(), primal::game_entity::is_alive));

    primal::frame::run(
        0.f,
        [&state]
        { CHECK(std::none_of(state.entity_ids.begin(), state.entity_ids.end(), primal::game_entity::is_alive)); });
}

TEST_CASE("transform update prepares 100000 matrices for parallel render reads")
{
    ScopedJobPool pool{};
    constexpr u32 entity_count{100'000};
    std::vector<primal::game_entity::EntityId> entity_ids;
    entity_ids.reserve(entity_count);

    primal::transform::InitInfo transform_info{};
    transform_info.rotation[3] = 1.f;
    for (u32 i{0}; i < entity_count; ++i)
    {
        transform_info.position[0] = static_cast<f32>(i);
        const primal::game_entity::EntityInfo info{.transform = &transform_info};
        entity_ids.push_back(primal::game_entity::create(info).get_id());
    }

    std::vector<u8> matrices_match(entity_count, 0);
    const auto start{std::chrono::steady_clock::now()};
    primal::transform::update_matrices();
    const auto elapsed{std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start)};

    primal::frame::run(
        0.f,
        [&entity_ids, &matrices_match]
        {
            primal::jobs::parallel_for(
                static_cast<u32>(entity_ids.size()),
                128,
                [&entity_ids, &matrices_match](u32 begin, u32 end)
                {
                    for (u32 i{begin}; i < end; ++i)
                    {
                        primal::math::m4x4 world{};
                        primal::math::m4x4 inverse_world{};
                        primal::transform::get_transform_matrices(entity_ids[i], world, inverse_world);
                        matrices_match[i] = world._41 == static_cast<f32>(i) && world._44 == 1.f;
                    }
                });
        });

    CHECK(std::all_of(matrices_match.begin(), matrices_match.end(), [](u8 match) { return match != 0; }));
    INFO(
        "100000 transform matrix update took " << elapsed.count() << " us with " << primal::jobs::worker_count()
                                               << " job-system threads");
    CHECK(elapsed.count() > 0);

    for (const primal::game_entity::EntityId entity_id : entity_ids)
    {
        primal::game_entity::queue_remove(entity_id);
    }
    primal::frame::run(0.f, [] {});
}

TEST_CASE("game entity ids are the game world's ids")
{
    primal::transform::InitInfo transform_info{};
    transform_info.rotation[3] = 1.f;
    const primal::game_entity::Entity entity{primal::game_entity::create({.transform = &transform_info})};
    const primal::id::id_type id{static_cast<primal::id::id_type>(entity.get_id())};
    primal::ecs::World &world{primal::game_entity::world()};

    CHECK(world.is_alive(id));
    world.add<ecs_tests::Health>(id, ecs_tests::Health{3});
    CHECK(world.get<ecs_tests::Health>(id)->value == 3);

    primal::game_entity::remove(entity.get_id());
    CHECK_FALSE(world.is_alive(id));
    CHECK_FALSE(primal::game_entity::is_alive(entity.get_id()));
}

TEST_CASE("component commands from a frame are applied at the next sync point")
{
    ScopedJobPool pool{};
    primal::transform::InitInfo transform_info{};
    transform_info.rotation[3] = 1.f;
    const primal::game_entity::Entity entity{primal::game_entity::create({.transform = &transform_info})};
    const primal::id::id_type id{static_cast<primal::id::id_type>(entity.get_id())};
    primal::ecs::World &world{primal::game_entity::world()};

    primal::frame::run(
        0.f,
        [&world, id]
        {
            primal::jobs::parallel_for(
                1,
                1,
                [&world, id](const u32, const u32) { world.queue_add<ecs_tests::Health>(id, ecs_tests::Health{9}); });
        });
    CHECK_FALSE(world.has<ecs_tests::Health>(id));

    primal::frame::run(0.f, [] {});
    CHECK(world.get<ecs_tests::Health>(id)->value == 9);
    primal::game_entity::remove(entity.get_id());
}

TEST_CASE("entity removal at sync skips queued component commands for that id")
{
    primal::transform::InitInfo transform_info{};
    transform_info.rotation[3] = 1.f;
    const primal::game_entity::Entity entity{primal::game_entity::create({.transform = &transform_info})};
    const primal::id::id_type id{static_cast<primal::id::id_type>(entity.get_id())};
    primal::ecs::World &world{primal::game_entity::world()};

    primal::frame::run(
        0.f,
        [&world, id, entity]
        {
            primal::game_entity::queue_remove(entity.get_id());
            world.queue_add<ecs_tests::Health>(id, ecs_tests::Health{1});
        });
    CHECK(world.is_alive(id));

    primal::frame::run(0.f, [] {});
    CHECK_FALSE(world.is_alive(id));
    CHECK_FALSE(primal::game_entity::is_alive(entity.get_id()));
}

TEST_CASE("each frame advances the game world's frame version")
{
    primal::ecs::World &world{primal::game_entity::world()};
    const u32 before{world.frame_version()};

    primal::frame::run(0.f, [] {});

    CHECK(world.frame_version() > before);
}

TEST_SUITE_END();
