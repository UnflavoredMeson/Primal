// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "ReflectModel.h"

#include <expected>
#include <string_view>
#include <vector>

namespace primal::reflect_tool
{

[[nodiscard]] auto parse_header(std::string_view source, std::string_view generated_include)
    -> std::expected<Header, std::vector<Diagnostic>>;

}
