// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"

namespace primal::graphics
{
struct UiDrawData;
}

namespace primal::graphics::d3d12
{
struct D3D12FrameInfo;
}

// The UI pass: graphics::UiDrawData drawn over a surface's target after the post-processing, one draw per command,
// with the vertices and the 16-bit indices copied into the frame's constant buffer.
namespace primal::graphics::d3d12::ui_pass
{

auto initialize() -> bool;
auto shutdown() -> void;
// Makes the UI pass's pipeline state object again from the current engine shaders (graphics::reload_shaders()).
auto recreate_pipelines() -> bool;

// The constant buffer bytes record() allocates for the UI of a frame (render_frame() reserves them first).
[[nodiscard]] auto frame_bytes(const UiDrawData *ui) -> u64;

// The target must be in D3D12_RESOURCE_STATE_RENDER_TARGET; its contents are kept.
auto record(
    id3d12_graphics_command_list *cmd_list,
    const UiDrawData &ui,
    const D3D12FrameInfo &d3d12_info,
    D3D12_CPU_DESCRIPTOR_HANDLE target_rtv) -> void;

}
