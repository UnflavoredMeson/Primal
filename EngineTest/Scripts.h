// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"
#include "EngineAPI/Actor.h"
#include "Utilities/MathTypes.h"

// Behaviors of the renderer test's actors. PRIMAL_TEST_STATIC=1 keeps the rotators and the wobbling object still, so
// that the pictures of two runs can be compared.
namespace engine_test
{

// Turns the actor around an axis, in radians per second.
auto add_rotator(primal::actor::Actor &actor, primal::math::v3 axis, f32 speed) -> void;
auto add_wibbly_wobbly(primal::actor::Actor &actor) -> void;
// Moves the actor with the "move" binding and turns it by dragging the left mouse button.
auto add_camera_controller(primal::actor::Actor &actor) -> void;

}
