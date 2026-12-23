// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Engine/Common/PlatformDetection.h"
#include "../Engine/Common/PrimitiveTypes.h"
#include "../Engine/Core/Log.h"

#include <charconv>
#include <chrono>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

#ifndef TEST_ENTITY_COMPONENTS
#define TEST_ENTITY_COMPONENTS 0
#endif
#ifndef TEST_WINDOW
#define TEST_WINDOW 0
#endif
#ifndef TEST_RENDERER
#define TEST_RENDERER 1
#endif
#ifndef TEST_SURFACES
#define TEST_SURFACES 0
#endif
#ifndef TEST_EDITOR_UI
#define TEST_EDITOR_UI 0
#endif

class Test
{
  public:
    virtual auto initialize() -> bool = 0;
    virtual auto run(float dt) -> void = 0;
    virtual auto shutdown() -> void = 0;
    // The test's result: 0 is success. A test that fails at the end (a validation message, for example) returns
    // non-zero here.
    [[nodiscard]] virtual auto result() const -> int
    {
        return 0;
    }
};

#if PRIMAL_PLATFORM_WINDOWS
// Lean: the full Windows.h pulls in winsock, whose shutdown() clashes with the tests' own.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#else
#endif
class TimeIt
{
  public:
    using clock = std::chrono::steady_clock;
    using time_stamp = clock::time_point;

    // Average frame time per second.
    constexpr auto dt_avg() const -> float
    {
        return _dt_avg * 1e-6f;
    }

    auto begin() -> void
    {
        _start = clock::now();
    }

    auto end() -> void
    {
        const auto dt{clock::now() - _start};
        _us_avg += (static_cast<float>(std::chrono::duration_cast<std::chrono::microseconds>(dt).count()) - _us_avg) /
                   static_cast<float>(_counter);
        ++_counter;
        _dt_avg = _us_avg;

        if (std::chrono::duration_cast<std::chrono::seconds>(clock::now() - _seconds).count() >= 1)
        {
            primal::log::info(
                primal::log::Category::test, "Avg. frame (ms): {:.6f} {} fps", _us_avg * 0.001f, _counter);
            _us_avg = 0.f;
            _counter = 1;
            _seconds = clock::now();
        }
    }

  private:
    float _dt_avg{16.7f};
    float _us_avg{0.f};
    int _counter{1};
    time_stamp _start;
    time_stamp _seconds{clock::now()};
};

// An environment variable's value: empty when it is not set.
[[nodiscard]] inline auto test_env_value(const char *const name) -> std::string
{
#ifdef _MSC_VER
    // std::getenv is deprecated by MSVC (C4996).
    char *env{nullptr};
    size_t size{0};
    if (_dupenv_s(&env, &size, name) != 0 || !env)
    {
        return {};
    }
    std::string value{env};
    std::free(env);
    return value;
#else
    const char *const env{std::getenv(name)};
    return env ? std::string{env} : std::string{};
#endif
}

// An environment variable's number: the fallback when it is not set or not a number.
[[nodiscard]] inline auto test_env_u32(const char *const name, const u32 fallback) -> u32
{
    const std::string value{test_env_value(name)};
    if (value.empty())
    {
        return fallback;
    }
    u32 result{fallback};
    const auto [end, error]{std::from_chars(value.data(), value.data() + value.size(), result)};
    if (error != std::errc{} || end != value.data() + value.size())
    {
        primal::log::error(primal::log::Category::test, "'{}' is not a number: '{}'", name, value);
        return fallback;
    }
    return result;
}

// An environment variable's flag: the fallback when it is not set, false when it is "0", true otherwise.
[[nodiscard]] inline auto test_env_bool(const char *const name, const bool fallback) -> bool
{
    const std::string value{test_env_value(name)};
    if (value.empty())
    {
        return fallback;
    }
    return value != "0";
}
