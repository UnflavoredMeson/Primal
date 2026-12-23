// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace primal::editor::ui
{

struct Pixels
{
    u32 width{0};
    u32 height{0};
    std::vector<u8> rgba; // 8 bits each, rows from the top without padding
};

// Nothing (a warning logged) for a file that is missing, broken, or larger than the UI's pictures ever are.
[[nodiscard]] auto load_png(const std::filesystem::path &file) -> std::optional<Pixels>;

}
