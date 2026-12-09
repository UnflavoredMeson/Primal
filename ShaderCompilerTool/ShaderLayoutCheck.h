// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"
#include "Spirv.h"

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace primal::shader_compiler
{

struct MemberLayout
{
    std::string_view name;
    u32 offset;
    u32 size;
};

enum class Usage : u8
{
    constant_buffer,
    structured_buffer,
    nested,
};

struct StructLayout
{
    std::string_view name;
    Usage usage;
    u32 size;
    std::span<const MemberLayout> members;
};

enum class LayoutCheckError : u8
{
    compile_failed,
    mismatch,
};

[[nodiscard]] auto compare_layouts(const SpirvModule &module, std::span<const StructLayout> expected)
    -> std::vector<std::string>;
[[nodiscard]] auto check_shared_type_layouts() -> std::expected<void, LayoutCheckError>;

}
