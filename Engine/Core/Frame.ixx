// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
module;

#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"

#include <concepts>

// The phases of a frame, in order: import primal.frame;
//
//     while (platform::pump_events())            // 1. input and window events (the caller)
//     {
//         frame::run(dt, [&] { graphics::render_frame(frames); });
//     }
//
// frame::run() runs
//     2. the sync point: entity commands, the game world's component commands, the actors' commands, then begin_play()
//        of the game scripts and of the actors and behaviors that are new since the last frame, then the messages that
//        were sent to actors;
//     3. the game update: update(dt) of the scripts, then of the actors with their behaviors, then the game's systems.
//        They write transform changes directly to the ECS;
//     4. the late update: late_update(dt) in the same order, for what follows something else, such as a camera;
//     5. the transform update: local/world matrices are computed (job system);
//     6. render: the function passed in (render preparation, recording, submit).
// Between phases nothing runs; structural changes (entities created or removed) only happen at the sync point or
// between frames.
export module primal.frame;

export namespace primal::frame
{

enum class Phase : u8
{
    between_frames, // also before the first frame, and in programs that don't call run() (the editor)
    sync,
    game_update,
    late_update,
    transform_update,
    render,
};

// The phase the frame thread is in. Any thread may ask.
[[nodiscard]] PRIMAL_API auto phase() -> Phase;

// The number of the frame that runs now (0 for the first one); between frames, the number of the next one.
[[nodiscard]] PRIMAL_API auto index() -> u64;

// True when entities may be created or removed directly (game_entity::create/remove): between frames and at the
// sync point. Scripts and jobs queue the change instead (game_entity::queue_create/queue_remove).
[[nodiscard]] PRIMAL_API auto structural_changes_allowed() -> bool;

namespace detail
{
// Phases 2 to 5; leaves the frame in Phase::render.
PRIMAL_API auto run_update_phases(f32 dt) -> void;

// Ends phase 6 and counts the frame.
PRIMAL_API auto end_frame() -> void;
}

// Runs one frame on the calling thread (the frame thread). dt is passed to the scripts.
template <typename F>
    requires std::invocable<F &>
auto run(f32 dt, F &&render) -> void
{
    detail::run_update_phases(dt);
    render();
    detail::end_frame();
}

}
