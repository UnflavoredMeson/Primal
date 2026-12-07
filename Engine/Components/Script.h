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
// Phase 2 of a frame (the sync point, after the queued entity commands): begin_play() of every script created
// since the last call. Scripts created by a begin_play() begin play in the same call.
PRIMAL_API auto begin_play_new_scripts() -> void;
// Phase 3 of a frame (frame::run()): every script's update(dt). Transform changes go into per-worker caches.
PRIMAL_API auto update_scripts(f32 dt) -> void;
// Phase 4: applies cached transform changes. frame::run() follows with transform::update_matrices().
PRIMAL_API auto apply_transform_changes() -> void;
// begin_play_new_scripts(), update_scripts() and apply_transform_changes(), for code that doesn't run frames
// (tests).
PRIMAL_API auto remove(const Component c) -> void;
PRIMAL_API auto update(const f32 dt) -> void;

}
