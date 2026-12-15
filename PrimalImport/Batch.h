// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace primal::import
{

struct BatchLine
{
    u32 line_number;
    std::vector<std::string> arguments;
};

[[nodiscard]] auto read_manifest(std::string_view text) -> std::expected<std::vector<BatchLine>, u32>;
[[nodiscard]] auto is_up_to_date(
    const std::filesystem::path &output,
    const std::filesystem::path &input,
    const std::filesystem::path &manifest) -> bool;
[[nodiscard]] auto run_batch(
    const std::filesystem::path &manifest,
    const std::filesystem::path &source_dir,
    const std::filesystem::path &output_dir) -> std::expected<u32, u32>;

}
