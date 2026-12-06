// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TestEntityComponents.h"

#include "../Engine/Components/Transform.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <random>

#if PRIMAL_PLATFORM_WINDOWS
#include <io.h>
#else
#include <unistd.h>
#endif

import primal.frame;

namespace
{

auto has_interactive_input() -> bool
{
#if PRIMAL_PLATFORM_WINDOWS
    return ::_isatty(::_fileno(stdin)) != 0;
#else
    return ::isatty(STDIN_FILENO) != 0;
#endif
}

}

using namespace primal;

auto EngineTest::initialize() -> bool
{
    std::srand(std::random_device{}());
    return true;
}

auto EngineTest::run(const float dt) -> void
{
    u32 non_interactive_frames{0};
    do
    {
        frame::run(
            dt,
            [this]
            {
                for (u32 i{0}; i < 10000; ++i)
                {
                    create_random();
                    remove_random();
                }
            });
        print_results();
        const bool interactive{has_interactive_input()};
        if (!interactive && non_interactive_frames++ == 0)
        {
            continue;
        }
        if (!interactive)
        {
            break;
        }
        const int key{std::getchar()};
        if (key == EOF || key == 'q')
        {
            break;
        }
    } while (true);

    frame::run(dt, [] {});
}

auto EngineTest::shutdown() -> void
{
}

auto EngineTest::on_entity_created(const game_entity::Entity entity, void *user_data) -> void
{
    auto &test{*static_cast<EngineTest *>(user_data)};
    assert(test._pending_creations > 0);
    --test._pending_creations;
    test._entities.push_back(entity);
}

auto EngineTest::create_random() -> void
{
    u32 count{static_cast<u32>(std::rand()) % 20};
    if (_entities.empty() && _pending_creations == 0)
    {
        count = 1000;
    }
    transform::InitInfo transform_info{};
    transform_info.rotation[3] = 1.f;
    const game_entity::EntityInfo entity_info{
        .transform = &transform_info,
    };

    while (count > 0)
    {
        ++_added;
        ++_pending_creations;
        game_entity::queue_create(entity_info, &EngineTest::on_entity_created, this);
        --count;
    }
}

auto EngineTest::remove_random() -> void
{
    u32 count{static_cast<u32>(std::rand()) % 20};
    if (_entities.size() < 1000)
    {
        return;
    }
    while (count > 0)
    {
        const u32 index{static_cast<u32>(std::rand()) % static_cast<u32>(_entities.size())};
        const game_entity::Entity entity{_entities[index]};
        assert(entity.is_valid() && id::is_valid(entity.get_id()));
        if (entity.is_valid())
        {
            game_entity::queue_remove(entity.get_id());
            _entities.erase(_entities.begin() + index);
            assert(game_entity::is_alive(entity.get_id()));
            ++_removed;
        }
        --count;
    }
}

auto EngineTest::print_results() const -> void
{
    log::info(log::Category::test, "Entities created: {}", _added);
    log::info(log::Category::test, "Entities deleted: {}", _removed);
    // The console loop prints its prompt next.
    log::flush();
}
