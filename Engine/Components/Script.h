// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "ComponentsCommon.h"

namespace primal::script
{

// Phase 2 of a frame (the sync point): start all registered game scripts before calling begin_play().
PRIMAL_API auto begin_play_new_scripts() -> void;
// Phase 3 of a frame (frame::run()): update all game scripts.
PRIMAL_API auto update_scripts(f32 dt) -> void;
// Phase 4.
PRIMAL_API auto late_update_scripts(f32 dt) -> void;
PRIMAL_API auto start_game_scripts() -> void;
PRIMAL_API auto end_game_scripts() -> void;
[[nodiscard]] PRIMAL_API auto game_script_count() -> u32;
// Starts and updates game scripts for code that doesn't run frames.
PRIMAL_API auto update(const f32 dt) -> void;

}
