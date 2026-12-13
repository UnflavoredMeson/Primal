// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Batch.h"

#include "Arguments.h"
#include "Core/Log.h"
#include "Import.h"

#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <system_error>
#include <utility>

namespace primal::import
{
namespace
{

[[nodiscard]] auto path_from_utf8(const std::string_view text) -> std::filesystem::path
{
    return std::filesystem::path{std::u8string{text.begin(), text.end()}};
}

[[nodiscard]] auto path_utf8(const std::filesystem::path &path) -> std::string
{
    const std::u8string text{path.u8string()};
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}

[[nodiscard]] auto generated_input(const std::string_view input) -> bool
{
    return input.starts_with("primitive:") || input == "brdf-lut";
}

}

auto read_manifest(const std::string_view text) -> std::expected<std::vector<BatchLine>, u32>
{
    std::vector<BatchLine> lines;
    size_t offset{};
    u32 line_number{1};
    while (offset <= text.size())
    {
        const size_t newline{text.find('\n', offset)};
        const size_t end{newline == std::string_view::npos ? text.size() : newline};
        std::istringstream stream{std::string{text.substr(offset, end - offset)}};
        std::vector<std::string> arguments;
        std::string argument;
        while (stream >> argument)
        {
            arguments.emplace_back(std::move(argument));
        }
        if (!arguments.empty() && !arguments.front().starts_with('#'))
        {
            if (arguments.size() < 2)
            {
                return std::unexpected{line_number};
            }
            lines.push_back(BatchLine{.line_number = line_number, .arguments = std::move(arguments)});
        }
        if (newline == std::string_view::npos)
        {
            break;
        }
        offset = newline + 1;
        ++line_number;
    }
    return lines;
}

auto is_up_to_date(
    const std::filesystem::path &output,
    const std::filesystem::path &input,
    const std::filesystem::path &manifest) -> bool
{
    std::error_code error{};
    if (!std::filesystem::is_regular_file(output, error) || error)
    {
        return false;
    }
    const auto output_time{std::filesystem::last_write_time(output, error)};
    if (error)
    {
        return false;
    }
    const auto manifest_time{std::filesystem::last_write_time(manifest, error)};
    if (error || output_time < manifest_time)
    {
        return false;
    }
    if (generated_input(path_utf8(input)))
    {
        return true;
    }
    if (!std::filesystem::is_regular_file(input, error) || error)
    {
        return false;
    }
    const auto input_time{std::filesystem::last_write_time(input, error)};
    return !error && output_time >= input_time;
}

auto run_batch(
    const std::filesystem::path &manifest,
    const std::filesystem::path &source_dir,
    const std::filesystem::path &output_dir) -> std::expected<u32, u32>
{
    std::ifstream file{manifest, std::ios::binary};
    if (!file)
    {
        log::error(log::Category::tools, "Could not open batch manifest '{}'.", path_utf8(manifest));
        return std::unexpected{1};
    }
    const std::string text{std::istreambuf_iterator<char>{file}, {}};
    if (file.bad())
    {
        log::error(log::Category::tools, "Could not read batch manifest '{}'.", path_utf8(manifest));
        return std::unexpected{1};
    }
    const auto lines{read_manifest(text)};
    if (!lines)
    {
        log::error(log::Category::tools, "Invalid batch manifest at line {}.", lines.error());
        return std::unexpected{lines.error()};
    }

    u32 imported{};
    for (const BatchLine &line : *lines)
    {
        const std::string_view input_text{line.arguments[0]};
        const bool generated{generated_input(input_text)};
        const std::filesystem::path input{
            generated ? path_from_utf8(input_text) : source_dir / path_from_utf8(input_text)};
        const std::filesystem::path output{output_dir / path_from_utf8(line.arguments[1])};
        if (is_up_to_date(output, input, manifest))
        {
            continue;
        }

        std::vector<std::string> argument_storage;
        argument_storage.reserve(line.arguments.size());
        argument_storage.emplace_back(path_utf8(input));
        argument_storage.emplace_back(path_utf8(output));
        argument_storage.insert(argument_storage.end(), line.arguments.begin() + 2, line.arguments.end());
        std::vector<std::string_view> arguments;
        arguments.reserve(argument_storage.size());
        for (const std::string &argument : argument_storage)
        {
            arguments.emplace_back(argument);
        }
        const auto command{parse_arguments(arguments)};
        if (!command)
        {
            log::error(log::Category::tools, "Invalid arguments in batch manifest at line {}.", line.line_number);
            return std::unexpected{line.line_number};
        }
        if (!run_import(*command))
        {
            return std::unexpected{line.line_number};
        }
        if (imported == std::numeric_limits<u32>::max())
        {
            log::error(log::Category::tools, "Batch import count exceeds the supported range.");
            return std::unexpected{line.line_number};
        }
        ++imported;
    }
    return imported;
}

}
