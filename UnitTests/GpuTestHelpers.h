// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PlatformDetection.h"
#include "Core/Log.h"

#include <doctest.h>

#include <cstdlib>
#include <ostream>
#include <string_view>

[[nodiscard]] inline auto gpu_unavailable(const std::string_view why) -> bool
{
    primal::log::warning(primal::log::Category::test, "GPU test unavailable: {}", why);
    MESSAGE("GPU test unavailable: " << why);
    bool require_gpu{};
#if PRIMAL_PLATFORM_WINDOWS
    char *required{nullptr};
    size_t required_size{};
    if (_dupenv_s(&required, &required_size, "PRIMAL_REQUIRE_GPU") == 0 && required != nullptr)
    {
        require_gpu = std::string_view{required} == "1";
    }
    std::free(required);
#else
    const char *const required{std::getenv("PRIMAL_REQUIRE_GPU")};
    require_gpu = required != nullptr && std::string_view{required} == "1";
#endif
    if (require_gpu)
    {
        FAIL("GPU tests are required but unavailable");
    }
    return true;
}
