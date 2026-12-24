// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "Components/Script.h"
#include "Components/Transform.h"
#include "ECS/Ecs.h"
#include "EngineAPI/GameScript.h"

#include <doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "GameScriptTests.generated.h"

import primal.frame;

using namespace primal;

TEST_SUITE_BEGIN("game script");

namespace game_script_tests
{

struct State
{
    u32 constructed{0};
    u32 begun{0};
    u32 updates{0};
    u32 late_updates{0};
    u32 updates_before_late{0};
    bool is_late_phase{false};
    u32 ended{0};
    bool every_script_exists_before_begin{true};
    bool create_entities{false};
    bool queue_requested{false};
    std::string rules_name;
    std::vector<std::string> begin_order;
    std::vector<std::string> end_order;
    game_entity::EntityId direct_entity{id::invalid_id};
    game_entity::EntityId queued_entity{id::invalid_id};
};

struct SystemCounter
{
    u32 updates_seen{0};
};

inline State state;

auto on_entity_created(game_entity::Entity entity, void *) -> void;
auto create_entity() -> game_entity::Entity;

PRIMAL_GAME_SCRIPT(.name = "Rules")
class RulesScript : public script::GameScript
{
    PRIMAL_GENERATED_BODY()
  public:
    RulesScript()
    {
        ++state.constructed;
    }

    auto begin_play() -> void override
    {
        ++state.begun;
        state.every_script_exists_before_begin = state.every_script_exists_before_begin && state.constructed == 2;
        state.begin_order.emplace_back(script_name());
        state.rules_name = script_name();
        if (state.create_entities)
        {
            state.direct_entity = create_entity().get_id();
        }
    }

    auto update(f32) -> void override
    {
        ++state.updates;
        if (state.create_entities && !state.queue_requested)
        {
            state.queue_requested = true;
            transform::InitInfo transform_info{};
            game_entity::queue_create({.transform = &transform_info}, &on_entity_created, nullptr);
        }
    }

    auto end_play() -> void override
    {
        ++state.ended;
        state.end_order.emplace_back(script_name());
    }
};

PRIMAL_GAME_SCRIPT(.name = "Observer")
class ObserverScript : public script::GameScript
{
    PRIMAL_GENERATED_BODY()
  public:
    ObserverScript()
    {
        ++state.constructed;
    }

    auto begin_play() -> void override
    {
        ++state.begun;
        state.every_script_exists_before_begin = state.every_script_exists_before_begin && state.constructed == 2;
        state.begin_order.emplace_back(script_name());
    }

    auto update(f32) -> void override
    {
        ++state.updates;
    }

    auto late_update(f32) -> void override
    {
        ++state.late_updates;
        state.updates_before_late = state.updates;
        state.is_late_phase = frame::phase() == frame::Phase::late_update;
    }

    auto end_play() -> void override
    {
        ++state.ended;
        state.end_order.emplace_back(script_name());
    }
};

auto on_entity_created(const game_entity::Entity entity, void *) -> void
{
    state.queued_entity = entity.get_id();
}

auto create_entity() -> game_entity::Entity
{
    transform::InitInfo transform_info{};
    return game_entity::create({.transform = &transform_info});
}

auto reset() -> void
{
    script::end_game_scripts();
    state = {};
}

auto register_game_update_system() -> void
{
    static const ecs::SystemId system{game_entity::world().add_system<SystemCounter>(
        "GameScriptTests.game_update",
        std::to_underlying(game_entity::SystemGroup::game_update),
        [](const ecs::ChunkView &view)
        {
            SystemCounter *const counters{view.write<SystemCounter>()};
            for (u32 row{0}; row < view.count(); ++row)
            {
                counters[row].updates_seen = state.updates;
            }
        })};
    static_cast<void>(system);
}

}

TEST_CASE("game scripts start at the first sync point and update every frame")
{
    game_script_tests::reset();
    CHECK(script::game_script_count() == 0);

    frame::run(1.f / 60.f, [] {});
    CHECK(script::game_script_count() == 2);
    CHECK(game_script_tests::state.constructed == 2);
    CHECK(game_script_tests::state.begun == 2);
    CHECK(game_script_tests::state.every_script_exists_before_begin);
    CHECK(game_script_tests::state.late_updates == 1);
    CHECK(game_script_tests::state.updates_before_late == 2);
    CHECK(game_script_tests::state.is_late_phase);
    CHECK(game_script_tests::state.updates == 2);
    CHECK(game_script_tests::state.rules_name == "Rules");

    frame::run(1.f / 60.f, [] {});
    CHECK(game_script_tests::state.updates == 4);
    script::end_game_scripts();
    CHECK(game_script_tests::state.ended == 2);
    CHECK(script::game_script_count() == 0);
}

TEST_CASE("game scripts end in reverse order")
{
    game_script_tests::reset();
    frame::run(1.f / 60.f, [] {});
    std::vector<std::string> expected{game_script_tests::state.begin_order};
    std::ranges::reverse(expected);

    script::end_game_scripts();
    CHECK(game_script_tests::state.end_order == expected);
}

TEST_CASE("game scripts restart after they end")
{
    game_script_tests::reset();
    frame::run(1.f / 60.f, [] {});
    script::end_game_scripts();
    game_script_tests::state = {};

    frame::run(1.f / 60.f, [] {});
    CHECK(game_script_tests::state.constructed == 2);
    CHECK(game_script_tests::state.begun == 2);
    CHECK(script::game_script_count() == 2);
    script::end_game_scripts();
}

TEST_CASE("game scripts create entities in begin_play and queue them in update")
{
    game_script_tests::reset();
    game_script_tests::state.create_entities = true;

    frame::run(1.f / 60.f, [] {});
    REQUIRE(id::is_valid(game_script_tests::state.direct_entity));
    CHECK(game_entity::is_alive(game_script_tests::state.direct_entity));
    CHECK(!id::is_valid(game_script_tests::state.queued_entity));

    frame::run(1.f / 60.f, [] {});
    REQUIRE(id::is_valid(game_script_tests::state.queued_entity));
    CHECK(game_entity::is_alive(game_script_tests::state.queued_entity));

    script::end_game_scripts();
    game_entity::remove(game_script_tests::state.queued_entity);
    game_entity::remove(game_script_tests::state.direct_entity);
}

TEST_CASE("game update systems run after game scripts")
{
    game_script_tests::reset();
    game_script_tests::register_game_update_system();
    const game_entity::Entity entity{game_script_tests::create_entity()};
    game_entity::world().add(entity.get_id(), game_script_tests::SystemCounter{});

    frame::run(1.f / 60.f, [] {});
    const game_script_tests::SystemCounter *const counter{
        game_entity::world().get<game_script_tests::SystemCounter>(entity.get_id())};
    REQUIRE(counter != nullptr);
    CHECK(counter->updates_seen == 2);

    script::end_game_scripts();
    game_entity::remove(entity.get_id());
}

TEST_SUITE_END();
