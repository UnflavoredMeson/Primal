// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanCommonHeaders.h"

namespace primal::graphics
{
struct UiDrawData;
}

namespace primal::graphics::vulkan
{
struct VulkanFrameInfo;
}

// The UI pass (counterpart of D3D12UiPass.h): graphics::UiDrawData drawn over a surface's target after
// post-processing, one draw per command, with its vertices and indices copied into the frame's constant buffer.
namespace primal::graphics::vulkan::ui_pass
{

auto initialize() -> bool;
auto shutdown() -> void;
// Rebuilds the pipelines after the engine shaders were reloaded.
auto reload() -> bool;

// The constant buffer bytes record() allocates for `ui` (render_frame() reserves them before the frame's allocations).
[[nodiscard]] auto frame_bytes(const UiDrawData *ui) -> u64;

// The target must be in VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; its contents are kept.
auto record(
    VkCommandBuffer cmd,
    const UiDrawData &ui,
    const VulkanFrameInfo &info,
    VkImageView target_view,
    VkFormat target_format) -> void;

}
