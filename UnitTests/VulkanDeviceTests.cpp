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

TEST_CASE("the validation counters count the messages of the layer")
{
    // A backend's validation layer reports its messages here, and the counters have to follow.
    graphics::reset_validation_stats(true);
    CHECK(graphics::validation_stats().error_count == 0);
    CHECK(graphics::validation_stats().warning_count == 0);

    graphics::report_validation_message(true);
    graphics::report_validation_message(false);
    graphics::report_validation_message(true);

    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 2);
    CHECK(stats.warning_count == 1);

    // A backend that starts again starts the counters again.
    graphics::reset_validation_stats(false);
    const auto reset{graphics::validation_stats()};
    CHECK(reset.error_count == 0);
    CHECK(reset.warning_count == 0);
    CHECK_FALSE(reset.is_enabled);
}

TEST_SUITE_END();
