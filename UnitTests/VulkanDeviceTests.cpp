// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "GpuTestHelpers.h"
#include "Graphics/Renderer.h"

#include <doctest.h>

using namespace primal;

TEST_SUITE_BEGIN("vulkan device");

TEST_CASE("the Vulkan backend starts and stops [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }

    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);

    graphics::shutdown();
}

TEST_CASE("the validation counters survive the shutdown [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }
    graphics::shutdown();

    // The counters are read after the backend stopped, so a test can check them at the end of its run.
    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);
}

TEST_SUITE_END();
