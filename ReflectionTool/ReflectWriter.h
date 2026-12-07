// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "ReflectModel.h"

#include <string>
#include <string_view>

namespace primal::reflect_tool
{

[[nodiscard]] auto file_id(std::string_view header_path) -> std::string;
[[nodiscard]] auto write_generated(const Header &header, std::string_view header_name, std::string_view id)
    -> std::string;

}
