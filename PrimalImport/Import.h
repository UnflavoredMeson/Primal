// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Arguments.h"

#include <expected>

namespace primal::import
{

enum class ImportError : u32
{
    input,
    processing,
    output,
};

[[nodiscard]] auto run_import(const Command &command) -> std::expected<void, ImportError>;

}
