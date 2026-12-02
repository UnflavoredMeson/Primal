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

PRIMAL_API auto create(const InitInfo info, const game_entity::Entity entity) -> Component;
PRIMAL_API auto remove(const Component c) -> void;
PRIMAL_API auto update(const f32 dt) -> void;

}
