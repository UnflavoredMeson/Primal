// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Platform/Platform.h"

#include <doctest.h>

#include <filesystem>

TEST_SUITE_BEGIN("platform");

TEST_CASE("executable_directory is the folder of the test binary")
{
    const std::filesystem::path directory{primal::platform::executable_directory()};
    CHECK(directory.is_absolute());
#if PRIMAL_PLATFORM_WINDOWS
    CHECK(std::filesystem::exists(directory / "UnitTests.exe"));
#else
    CHECK(std::filesystem::exists(directory / "UnitTests"));
#endif
    const bool is_debug_or_release{directory.filename() == "Debug" || directory.filename() == "Release"};
    CHECK(is_debug_or_release);
}

TEST_SUITE_END();
