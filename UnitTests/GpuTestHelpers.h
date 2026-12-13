// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Core/Log.h"

#include <doctest.h>

#include <cstdlib>
#include <string_view>

[[nodiscard]] inline auto gpu_unavailable(const std::string_view why) -> bool
{
    primal::log::warning(primal::log::Category::test, "GPU test unavailable: {}", why);
    MESSAGE("GPU test unavailable: " << why);
    const char *const required{std::getenv("PRIMAL_REQUIRE_GPU")};
    if (required != nullptr && std::string_view{required} == "1")
    {
        FAIL("GPU tests are required but unavailable");
    }
    return true;
}
