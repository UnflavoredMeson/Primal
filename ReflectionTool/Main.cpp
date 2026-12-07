// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ReflectParser.h"
#include "ReflectWriter.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{

auto read_file(const std::filesystem::path &path, std::string &contents) -> bool
{
    std::ifstream file{path, std::ios::binary};
    if (!file)
    {
        return false;
    }
    contents.assign(std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{});
    return file.good() || file.eof();
}

auto print_usage() -> int
{
    std::fprintf(stderr, "Usage: PrimalReflectGen --out <folder> [--list <file>] <file>...\n");
    return 2;
}

}

auto main(const int argc, char **argv) -> int
{
    const std::vector<std::string_view> arguments{argv + 1, argv + argc};
    std::filesystem::path output_directory;
    std::vector<std::filesystem::path> headers;
    for (std::size_t i{0}; i < arguments.size(); ++i)
    {
        if (arguments[i] == "--out")
        {
            if (i + 1 == arguments.size())
            {
                return print_usage();
            }
            output_directory = arguments[++i];
        }
        else if (arguments[i] == "--list")
        {
            if (i + 1 == arguments.size())
            {
                return print_usage();
            }
            const std::filesystem::path list_path{arguments[++i]};
            std::string contents;
            if (!read_file(list_path, contents))
            {
                std::fprintf(stderr, "%s: error: can't read file list\n", list_path.string().c_str());
                return 1;
            }
            std::size_t begin{0};
            while (begin < contents.size())
            {
                const std::size_t newline{contents.find('\n', begin)};
                const std::size_t end{newline == std::string::npos ? contents.size() : newline};
                std::string_view entry{contents.data() + begin, end - begin};
                if (!entry.empty() && entry.back() == '\r')
                {
                    entry.remove_suffix(1);
                }
                if (!entry.empty())
                {
                    headers.emplace_back(entry);
                }
                begin = newline == std::string::npos ? contents.size() : newline + 1;
            }
        }
        else if (arguments[i].starts_with("--"))
        {
            return print_usage();
        }
        else
        {
            headers.emplace_back(arguments[i]);
        }
    }
    if (output_directory.empty() || headers.empty())
    {
        return print_usage();
    }

    int result{0};
    std::set<std::string> generated_stems;
    for (const std::filesystem::path &header : headers)
    {
        const std::string generated_name{header.stem().string() + ".generated.h"};
        std::string source;
        if (!read_file(header, source))
        {
            std::fprintf(stderr, "%s: error: can't read file\n", header.string().c_str());
            result = 1;
            continue;
        }
        const auto parsed{primal::reflect_tool::parse_header(source, generated_name)};
        if (!parsed)
        {
            for (const primal::reflect_tool::Diagnostic &diagnostic : parsed.error())
            {
                std::fprintf(
                    stderr, "%s:%d: error: %s\n", header.string().c_str(), diagnostic.line, diagnostic.message.c_str());
            }
            result = 1;
            continue;
        }
        if (!parsed->needs_generated())
        {
            continue;
        }
        if (!generated_stems.insert(generated_name).second)
        {
            std::fprintf(
                stderr,
                "%s: error: another reflected input has the same stem; output would overwrite %s\n",
                header.string().c_str(),
                generated_name.c_str());
            result = 1;
            continue;
        }
        const std::string generated{primal::reflect_tool::write_generated(
            *parsed,
            header.filename().string(),
            primal::reflect_tool::file_id(std::filesystem::absolute(header).generic_string()))};
        const std::filesystem::path output_path{output_directory / generated_name};
        std::string previous;
        if (read_file(output_path, previous) && previous == generated)
        {
            continue;
        }
        std::error_code error;
        std::filesystem::create_directories(output_directory, error);
        if (error)
        {
            std::fprintf(stderr, "%s: error: can't create output directory\n", output_directory.string().c_str());
            result = 1;
            continue;
        }
        std::ofstream file{output_path, std::ios::binary};
        file << generated;
        if (!file)
        {
            std::fprintf(stderr, "%s: error: can't write generated header\n", output_path.string().c_str());
            result = 1;
        }
    }
    return result;
}
