// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "GpuTestHelpers.h"
#include "Graphics/Renderer.h"
#include "Graphics/Vulkan/VulkanContent.h"
#include "Graphics/Vulkan/VulkanMemoryAllocator.h"

#include <doctest.h>

using namespace primal;

TEST_SUITE_BEGIN("vulkan content");

TEST_CASE("the content layer makes a mesh and a texture [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }

    // The mesh's parts and the texture's bytes come back unchanged, and the texture takes a heap slot.
    CHECK(graphics::vulkan::content::content_self_test());

    graphics::shutdown();

    // The counters are read after the shutdown: the deferred destroys are covered too.
    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);

    // Nothing is left allocated.
    CHECK(graphics::vulkan::memory::allocation_count() == 0);
}

TEST_SUITE_END();
