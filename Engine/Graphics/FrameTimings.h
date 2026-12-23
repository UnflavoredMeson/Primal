// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"

#include <chrono>

namespace primal::graphics
{

// The clock the timings are measured with.
using frame_clock = std::chrono::steady_clock;

// The milliseconds since 'start'. The difference is taken before it becomes an f32: the clock counts from the machine's
// start, and after a few days an f32 of that is only good to 32 ms.
[[nodiscard]] inline auto ms_since(const frame_clock::time_point start) -> f32
{
    return std::chrono::duration<f32, std::milli>(frame_clock::now() - start).count();
}

// The frame's phases, in milliseconds. The renderer fills them in; the caller reads the averages since the last call.
struct FrameTimings
{
    f32 scene_prepare_ms{0.f}; // the scene's render items and light sets
    f32 collect_ms{0.f};       // the content gather and the allocation
    f32 jobs_ms{0.f};          // the job pass: the data's fills and the recording's batches
    f32 record_ms{0.f};        // the frame thread's recording
    f32 submit_ms{0.f};        // the submit and the present
    f32 total_ms{0.f};         // the whole frame
    u32 frames{0};             // the frames the averages are over
    u32 render_items{0};       // the items the last frame drew
};

// The backend reports the phases of the frame it recorded. The phases are the same on both backends: the job pass is
// timed on its own, so the recording it does is not hidden in another phase.
PRIMAL_API auto report_frame_timings(f32 collect_ms, f32 jobs_ms, f32 record_ms, f32 submit_ms, u32 render_items)
    -> void;
// The scene reports the time its own preparation took.
PRIMAL_API auto report_scene_prepare(f32 ms) -> void;
// The averages since the last call; the accumulator starts again.
[[nodiscard]] PRIMAL_API auto frame_timings() -> FrameTimings;

} // namespace primal::graphics
