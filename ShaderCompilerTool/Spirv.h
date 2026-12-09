// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace primal::shader_compiler
{

enum class SpirvError : u8
{
    too_short,
    bad_magic,
    damaged_instruction,
};

struct SpirvDecoration
{
    std::optional<u32> binding;
    std::optional<u32> descriptor_set;
    std::optional<u32> array_stride;
    std::optional<u32> matrix_stride;
};

struct SpirvMemberDecoration
{
    std::optional<u32> offset;
    std::optional<u32> matrix_stride;
    bool row_major{false};
};

struct SpirvType
{
    enum class Kind : u8
    {
        integer,
        floating_point,
        vector,
        matrix,
        array,
        runtime_array,
        structure,
        pointer,
    };

    Kind kind;
    u32 width{0};
    u32 element_type{0};
    u32 element_count{0};
    u32 length_id{0};
    u32 pointee_type{0};
    u32 storage_class{0};
    std::vector<u32> members;
};

struct SpirvVariable
{
    u32 type_id;
    u32 storage_class;
};

struct SpirvModule
{
    std::unordered_map<u32, std::string> names;
    std::unordered_map<u64, std::string> member_names;
    std::unordered_map<u32, SpirvDecoration> decorations;
    std::unordered_map<u64, SpirvMemberDecoration> member_decorations;
    std::unordered_map<u32, SpirvType> types;
    std::unordered_map<u32, u64> constants;
    std::unordered_map<u32, SpirvVariable> variables;
};

[[nodiscard]] constexpr auto member_key(const u32 structure_id, const u32 member_index) -> u64
{
    return (static_cast<u64>(structure_id) << 32) | member_index;
}

[[nodiscard]] auto read_spirv(std::span<const u32> words) -> std::expected<SpirvModule, SpirvError>;

}
