// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/PlatformDetection.h"
#include "Common/PrimitiveTypes.h"
#include "Utilities/Vector.h"

#if PRIMAL_PLATFORM_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <objbase.h>
#endif

#include <filesystem>
#include <functional>
#include <string>
#include <utility>

class Progression
{
  public:
    using progress_callback = std::function<void(u32 value, u32 max_value)>;

    Progression() = default;
    explicit Progression(progress_callback callback)
        : _callback{std::move(callback)}
    {
    }

    DISABLE_COPY(Progression);

    auto callback(const u32 value, const u32 max_value) -> void
    {
        _value = value;
        _max_value = max_value;
        if (_callback)
        {
            _callback(value, max_value);
        }
    }

    [[nodiscard]] constexpr auto max_value() const -> u32
    {
        return _max_value;
    }
    [[nodiscard]] constexpr auto value() const -> u32
    {
        return _value;
    }

  private:
    progress_callback _callback;
    u32 _value{0};
    u32 _max_value{0};
};

inline auto file_exists(const std::filesystem::path &file) -> bool
{
    std::error_code error{};
    return std::filesystem::is_regular_file(file, error);
}

inline auto to_wstring(const char *const cstr) -> std::wstring
{
    std::string s{cstr};
    return {s.begin(), s.end()};
}

// For the log. Not path.string(): on Windows that throws for a name that the system's code page can't hold.
[[nodiscard]] inline auto path_utf8(const std::filesystem::path &path) -> std::string
{
    const std::u8string text{path.u8string()};
    return {text.begin(), text.end()};
}

// COM on the calling thread (WIC needs it): the editor's threads have it already, a test's or a tool's may not. Once
// per thread and never undone; the multithreaded apartment is also kept for the process so a WIC factory outlives
// worker threads that end. Nothing on other platforms.
inline auto initialize_com_on_this_thread() -> void
{
#if PRIMAL_PLATFORM_WINDOWS
    static const bool keeps_mta{[]
                                {
                                    CO_MTA_USAGE_COOKIE cookie{};
                                    return SUCCEEDED(::CoIncrementMTAUsage(&cookie));
                                }()};
    static_cast<void>(keeps_mta);
    thread_local const HRESULT result{::CoInitializeEx(nullptr, COINIT_MULTITHREADED)};
    static_cast<void>(result);
#endif
}

inline auto split(const std::string &s, const char delimiter) -> primal::utl::vector<std::string>
{
    std::size_t start{0};
    std::size_t end{0};
    std::string substring;
    primal::utl::vector<std::string> strings;

    while ((end = s.find(delimiter, start)) != std::string::npos)
    {
        substring = s.substr(start, end - start);
        start = end + sizeof(char);
        strings.emplace_back(substring);
    }

    strings.emplace_back(s.substr(start));
    return strings;
}
