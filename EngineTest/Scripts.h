// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Components/Entity.h"

namespace engine_test
{

auto register_camera(primal::game_entity::EntityId entity) -> void;
auto unregister_camera(primal::game_entity::EntityId entity) -> void;
auto add_rotator(primal::game_entity::EntityId entity, primal::math::v3 axis, f32 speed) -> void;
auto add_wibbly_wobbly(primal::game_entity::EntityId entity) -> void;

}
