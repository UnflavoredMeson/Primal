// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "../Engine/Components/Entity.h"
#include "../Engine/Utilities/Vector.h"
#include "Test.h"

using namespace primal;

class EngineTest : public Test
{
  public:
    auto initialize() -> bool override;
    auto run(float dt) -> void override;
    auto shutdown() -> void override;

  private:
    static auto on_entity_created(game_entity::Entity entity, void *user_data) -> void;
    auto create_random() -> void;
    auto remove_random() -> void;
    auto print_results() const -> void;

    utl::vector<game_entity::Entity> _entities;
    u32 _pending_creations{0};
    u32 _added{0};
    u32 _removed{0};
};
