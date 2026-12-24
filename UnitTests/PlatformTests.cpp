// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Platform/FileActions.h"
#include "Platform/Platform.h"

#include <doctest.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

using namespace primal;

namespace
{

#if PRIMAL_PLATFORM_LINUX
// Sets an environment variable for one scope and puts the old value back after.
class ScopedEnv
{
  public:
    ScopedEnv(const char *const name, const char *const value)
        : _name{name}
    {
        if (const char *const old{std::getenv(name)})
        {
            _old = old;
        }
        ::setenv(name, value, 1);
    }
    ~ScopedEnv()
    {
        if (_old)
        {
            ::setenv(_name, _old->c_str(), 1);
        }
        else
        {
            ::unsetenv(_name);
        }
    }
    ScopedEnv(const ScopedEnv &) = delete;
    auto operator=(const ScopedEnv &) -> ScopedEnv & = delete;
    ScopedEnv(ScopedEnv &&) = delete;
    auto operator=(ScopedEnv &&) -> ScopedEnv & = delete;

  private:
    const char *_name;
    std::optional<std::string> _old;
};
#endif

}

TEST_SUITE_BEGIN("platform");

TEST_CASE("the user's folders are absolute")
{
    CHECK(platform::documents_folder().is_absolute());
    CHECK(platform::user_config_folder().is_absolute());
}

#if PRIMAL_PLATFORM_LINUX
TEST_CASE("the config folder follows XDG_CONFIG_HOME")
{
    {
        const ScopedEnv xdg{"XDG_CONFIG_HOME", "/tmp/primal-xdg-test"};
        CHECK(platform::user_config_folder() == std::filesystem::path{"/tmp/primal-xdg-test"});
    }
    {
        // A relative value is ignored, as the XDG specification says.
        const ScopedEnv home{"HOME", "/tmp/primal-home-test"};
        const ScopedEnv xdg{"XDG_CONFIG_HOME", "relative/path"};
        CHECK(platform::user_config_folder() == std::filesystem::path{"/tmp/primal-home-test/.config"});
    }
}
#endif

TEST_CASE("the file manager isn't opened on a path that isn't there")
{
    const auto result{
        platform::show_in_file_manager(std::filesystem::temp_directory_path() / "primal-no-such-folder" / "file")};
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == platform::ProcessError::not_found);
}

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
