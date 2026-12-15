// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Arguments.h"
#include "Batch.h"
#include "Common/PlatformDetection.h"
#include "ContentTools.h"
#include "Core/Log.h"
#include "Import.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#if PRIMAL_PLATFORM_WINDOWS
#include <Windows.h>
#include <objbase.h>
#endif

import primal.jobs;

namespace
{

#if PRIMAL_PLATFORM_WINDOWS
bool com_initialized{};
#endif

auto initialize() -> bool
{
    primal::log::set_console_style(primal::log::ConsoleStyle::plain);
    primal::log::initialize();
#if PRIMAL_PLATFORM_WINDOWS
    const HRESULT com_result{CoInitializeEx(nullptr, COINIT_MULTITHREADED)};
    if (FAILED(com_result) && com_result != RPC_E_CHANGED_MODE)
    {
        primal::log::error(primal::log::Category::tools, "Could not initialize COM for Windows Imaging Component.");
        return false;
    }
    com_initialized = SUCCEEDED(com_result);
#endif
    primal::jobs::initialize();
    return true;
}

auto shutdown() -> void
{
    primal::tools::shutdown_content_tools();
    primal::jobs::shutdown();
#if PRIMAL_PLATFORM_WINDOWS
    if (com_initialized)
    {
        CoUninitialize();
        com_initialized = false;
    }
#endif
    primal::log::shutdown();
}

[[nodiscard]] auto argument_error_text(const primal::import::ArgumentError error) -> std::string_view
{
    switch (error)
    {
        case primal::import::ArgumentError::usage:
            return "Usage: PrimalImport <input> <output> [options] | --list <fbx> | --batch <manifest> <source dir> "
                   "<output dir>";
        case primal::import::ArgumentError::unknown_option: return "Unknown option.";
        case primal::import::ArgumentError::bad_value: return "Invalid option value for this input.";
        case primal::import::ArgumentError::unknown_input: return "Unknown input type or file extension.";
    }
    return "Invalid arguments.";
}

[[nodiscard]] auto run(const std::span<const std::string_view> arguments) -> int
{
    if (!arguments.empty() && arguments.front() == "--batch")
    {
        const auto batch{primal::import::parse_batch_arguments(arguments)};
        if (!batch)
        {
            primal::log::error(primal::log::Category::tools, "{}", argument_error_text(batch.error()));
            return 2;
        }
        const auto result{primal::import::run_batch(batch->manifest, batch->source_dir, batch->output_dir)};
        if (!result)
        {
            primal::log::error(primal::log::Category::tools, "Batch failed at manifest line {}.", result.error());
            return 1;
        }
        return 0;
    }

    const auto command{primal::import::parse_arguments(arguments)};
    if (!command)
    {
        primal::log::error(primal::log::Category::tools, "{}", argument_error_text(command.error()));
        return 2;
    }
    const auto result{primal::import::run_import(*command)};
    return result ? 0 : 1;
}

#if PRIMAL_PLATFORM_WINDOWS
[[nodiscard]] auto to_utf8(const std::wstring_view value) -> std::optional<std::string>
{
    if (value.empty())
    {
        return std::string{};
    }
    const int size{WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr)};
    if (size == 0)
    {
        return std::nullopt;
    }
    std::string result(static_cast<size_t>(size), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            value.data(),
            static_cast<int>(value.size()),
            result.data(),
            size,
            nullptr,
            nullptr) != size)
    {
        return std::nullopt;
    }
    return result;
}
#endif

}

#if PRIMAL_PLATFORM_WINDOWS
auto wmain(const int argc, wchar_t **argv) -> int // NOLINT(bugprone-exception-escape)
{
    if (!initialize())
    {
        primal::log::shutdown();
        return 1;
    }
    std::vector<std::string> storage;
    std::vector<std::string_view> arguments;
    storage.reserve(static_cast<size_t>(argc > 1 ? argc - 1 : 0));
    arguments.reserve(storage.capacity());
    for (int index{1}; index < argc; ++index)
    {
        const auto value{to_utf8(argv[index])};
        if (!value)
        {
            primal::log::error(primal::log::Category::tools, "Command line contains invalid UTF-16.");
            shutdown();
            return 2;
        }
        storage.emplace_back(*value);
    }
    for (const std::string &value : storage)
    {
        arguments.emplace_back(value);
    }
    const int result{run(arguments)};
    shutdown();
    return result;
}
#else
auto main(const int argc, char **argv) -> int
{
    if (!initialize())
    {
        primal::log::shutdown();
        return 1;
    }
    std::vector<std::string_view> arguments;
    arguments.reserve(static_cast<size_t>(argc > 1 ? argc - 1 : 0));
    for (int index{1}; index < argc; ++index)
    {
        arguments.emplace_back(argv[index]);
    }
    const int result{run(arguments)};
    shutdown();
    return result;
}
#endif
