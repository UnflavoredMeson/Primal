// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "ComponentsCommon.h"

namespace primal::script
{

struct InitInfo
{
    detail::script_creator script_creator;
};

PRIMAL_API auto create(InitInfo info, game_entity::Entity entity) -> Component;
PRIMAL_API void remove(Component c);
PRIMAL_API void update(f32 dt);

}
