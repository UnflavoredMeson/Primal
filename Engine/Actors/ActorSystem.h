// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"
#include "../EngineAPI/Actor.h"

// What the frame calls for the actors. Game code uses EngineAPI/Actor.h.
namespace primal::actor::system
{

// The sync point: what was queued, in that order.
auto process_queued() -> void;
// Then begin_play() of what is new, also of what these add.
auto begin_play_new() -> void;
// The messages that were sent until now. begin_play_new() comes once more after it, for what the handlers spawned.
auto deliver_messages() -> void;
// Forgets them, and which ones were warned about.
auto drop_messages() -> void;
auto update(f32 dt) -> void;
auto late_update(f32 dt) -> void;

// Whether the actor, or its behavior of that number (0: the actor), is there or being made.
[[nodiscard]] auto is_there(ActorId id, u64 behavior) -> bool;

// How many entries of the list of actors were looked at so far to remove actors from it, for a test: that must not grow
// with the number of actors for each one removed.
[[nodiscard]] PRIMAL_API auto removal_steps() -> u64;
// The messages that wait for the next sync point, for a test.
[[nodiscard]] PRIMAL_API auto waiting_messages() -> u32;

}
