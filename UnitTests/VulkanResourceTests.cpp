// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "GpuTestHelpers.h"
#include "Graphics/Renderer.h"
#include "Graphics/Vulkan/VulkanMemoryAllocator.h"
#include "Graphics/Vulkan/VulkanResources.h"

#include <doctest.h>

using namespace primal;

TEST_SUITE_BEGIN("vulkan resources");

TEST_CASE("the resource layer creates and frees its resources [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }

    // A buffer (with data through the upload path), a CPU-accessible buffer, an image with a view and a heap slot.
    CHECK(graphics::vulkan::resource_self_test());

    graphics::shutdown();

    // The counters are read after the shutdown: the deferred destroys are covered too.
    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);

    // Nothing is left allocated.
    CHECK(graphics::vulkan::memory::allocation_count() == 0);
}

TEST_SUITE_END();
