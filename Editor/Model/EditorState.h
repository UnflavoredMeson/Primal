// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "EditorCamera.h"
#include "Graphics/Renderer.h"
#include "LogView.h"
#include "Utilities/MathTypes.h"

#include <algorithm>

// Everything the editor's panels show and change. The app makes one; panels keep nothing of their own.
namespace primal::editor::model
{

struct ViewportState
{
    graphics::Surface surface; // made and resized by the app
    math::u32v2 wanted_size{}; // the panel's size in pixels; (0, 0) until it was drawn once
    bool is_visible{false};    // drawn in this frame: nothing is rendered for a closed or hidden panel
};

struct EditorState
{
    LogView log;
    LogFilter log_filter{};
    bool log_follows_end{true};

    EditorCamera camera{};
    ViewportState viewport{};

    bool is_layout_reset_wanted{false}; // the next frame docks the panels as at the first start
    bool is_exit_wanted{false};
};

// The time a frame moves things by. A file dialog or a debugger can hold the editor for minutes between two frames,
// and the camera must not jump that far.
[[nodiscard]] constexpr auto frame_seconds(const f32 measured) -> f32
{
    constexpr f32 longest{0.1f};
    return std::clamp(measured, 0.f, longest);
}

}
