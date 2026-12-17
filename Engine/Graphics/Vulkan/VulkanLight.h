// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Port of Direct3D12/D3D12Light.h (Copyright (c) Arash Khatami): the Vulkan counterpart of the light buffers.
#pragma once
#include "Graphics/Lights.h"
#include "VulkanCommonHeaders.h"
#include "VulkanHelpers.h"

namespace primal::graphics::vulkan
{
struct VulkanFrameInfo;
}

namespace primal::graphics::vulkan::light
{

// The GPU copies of the light sets (Graphics/Lights.h): one set per frame in flight, uploaded through the staging
// path. The surfaces of a frame share the frame's light set.
auto initialize() -> bool;
auto shutdown() -> void;

// Copies the light set's shader data into the frame's buffers and uploads them.
auto update_light_buffers(const VulkanFrameInfo &vulkan_info) -> void;
[[nodiscard]] auto non_cullable_light_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange;
[[nodiscard]] auto cullable_light_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange;
// The culling buffers exist so the set 0 descriptors are valid; the tiled culling that reads them is not here yet, so
// the point and the spot lights are not drawn.
[[nodiscard]] auto culling_info_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange;
[[nodiscard]] auto bounding_spheres_buffer(const VulkanFrameInfo &vulkan_info) -> vkx::BufferRange;

using graphics::light::ambient_light;
using graphics::light::cullable_light_count;
using graphics::light::non_cullable_light_count;
}
