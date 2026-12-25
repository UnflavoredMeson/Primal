// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"

// What the frame calls for the actors. Game code uses EngineAPI/Actor.h.
namespace primal::actor::system
{

// The sync point: what was queued, in that order.
auto process_queued() -> void;
// Then begin_play() of what is new, also of what these add.
auto begin_play_new() -> void;
auto update(f32 dt) -> void;
auto late_update(f32 dt) -> void;

// How many entries of the list of actors were looked at so far to remove actors from it, for a test: that must not grow
// with the number of actors for each one removed.
[[nodiscard]] PRIMAL_API auto removal_steps() -> u64;

}
