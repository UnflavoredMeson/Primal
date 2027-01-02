// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PathText.h"

namespace primal::editor::model
{

auto to_utf8(const std::filesystem::path &path) -> std::string
{
    const std::u8string text{path.u8string()};
    return {text.begin(), text.end()};
}

auto to_portable_text(const std::filesystem::path &path) -> std::string
{
    const std::u8string text{path.generic_u8string()};
    return {text.begin(), text.end()};
}

auto path_from_utf8(const std::string_view text) -> std::filesystem::path
{
    return std::filesystem::path{std::u8string{text.begin(), text.end()}};
}

}
