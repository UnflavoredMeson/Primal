// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Spirv.h"

#include <utility>

namespace primal::shader_compiler
{
namespace
{

constexpr u32 spirv_magic{0x07230203};

enum class Opcode : u16
{
    name = 5,
    member_name = 6,
    constant = 43,
    variable = 59,
    decorate = 71,
    member_decorate = 72,
    type_int = 21,
    type_float = 22,
    type_vector = 23,
    type_matrix = 24,
    type_array = 28,
    type_runtime_array = 29,
    type_structure = 30,
    type_pointer = 32,
};

enum class Decoration : u32
{
    row_major = 4,
    column_major = 5,
    array_stride = 6,
    matrix_stride = 7,
    binding = 33,
    descriptor_set = 34,
    offset = 35,
};

auto decode_string(const std::span<const u32> words, std::string &text) -> bool
{
    for (const u32 word : words)
    {
        for (u32 shift{0}; shift < 32; shift += 8)
        {
            const char character{static_cast<char>((word >> shift) & 0xff)};
            if (character == '\0')
            {
                return true;
            }
            text += character;
        }
    }
    return false;
}

auto parse_instruction(const std::span<const u32> instruction, SpirvModule &module) -> bool
{
    const u16 opcode{static_cast<u16>(instruction[0] & 0xffff)};
    switch (static_cast<Opcode>(opcode))
    {
        case Opcode::name:
        {
            if (instruction.size() < 3)
            {
                return false;
            }
            std::string name;
            if (!decode_string(instruction.subspan(2), name))
            {
                return false;
            }
            module.names[instruction[1]] = std::move(name);
            return true;
        }
        case Opcode::member_name:
        {
            if (instruction.size() < 4)
            {
                return false;
            }
            std::string name;
            if (!decode_string(instruction.subspan(3), name))
            {
                return false;
            }
            module.member_names[member_key(instruction[1], instruction[2])] = std::move(name);
            return true;
        }
        case Opcode::decorate:
        {
            if (instruction.size() < 3)
            {
                return false;
            }
            const auto decoration{static_cast<Decoration>(instruction[2])};
            if (decoration != Decoration::binding && decoration != Decoration::descriptor_set &&
                decoration != Decoration::array_stride && decoration != Decoration::matrix_stride)
            {
                return true;
            }
            if (instruction.size() < 4)
            {
                return false;
            }
            SpirvDecoration &values{module.decorations[instruction[1]]};
            switch (decoration)
            {
                case Decoration::binding: values.binding = instruction[3]; break;
                case Decoration::descriptor_set: values.descriptor_set = instruction[3]; break;
                case Decoration::array_stride: values.array_stride = instruction[3]; break;
                case Decoration::matrix_stride: values.matrix_stride = instruction[3]; break;
                default: break;
            }
            return true;
        }
        case Opcode::member_decorate:
        {
            if (instruction.size() < 4)
            {
                return false;
            }
            const auto decoration{static_cast<Decoration>(instruction[3])};
            if (decoration != Decoration::offset && decoration != Decoration::matrix_stride &&
                decoration != Decoration::row_major && decoration != Decoration::column_major)
            {
                return true;
            }
            if ((decoration == Decoration::offset || decoration == Decoration::matrix_stride) && instruction.size() < 5)
            {
                return false;
            }
            SpirvMemberDecoration &values{module.member_decorations[member_key(instruction[1], instruction[2])]};
            if (decoration == Decoration::offset)
            {
                values.offset = instruction[4];
            }
            else if (decoration == Decoration::matrix_stride)
            {
                values.matrix_stride = instruction[4];
            }
            else if (decoration == Decoration::row_major)
            {
                values.row_major = true;
            }
            else
            {
                values.row_major = false;
            }
            return true;
        }
        case Opcode::type_int:
        case Opcode::type_float:
        {
            if (instruction.size() < (opcode == static_cast<u16>(Opcode::type_int) ? 4 : 3))
            {
                return false;
            }
            module.types[instruction[1]] = {
                .kind = opcode == static_cast<u16>(Opcode::type_int) ? SpirvType::Kind::integer
                                                                     : SpirvType::Kind::floating_point,
                .width = instruction[2]};
            return true;
        }
        case Opcode::type_vector:
        case Opcode::type_matrix:
        {
            if (instruction.size() < 4)
            {
                return false;
            }
            module.types[instruction[1]] = {
                .kind =
                    opcode == static_cast<u16>(Opcode::type_vector) ? SpirvType::Kind::vector : SpirvType::Kind::matrix,
                .element_type = instruction[2],
                .element_count = instruction[3]};
            return true;
        }
        case Opcode::type_array:
        {
            if (instruction.size() < 4)
            {
                return false;
            }
            module.types[instruction[1]] = {
                .kind = SpirvType::Kind::array, .element_type = instruction[2], .length_id = instruction[3]};
            return true;
        }
        case Opcode::type_runtime_array:
        {
            if (instruction.size() < 3)
            {
                return false;
            }
            module.types[instruction[1]] = {.kind = SpirvType::Kind::runtime_array, .element_type = instruction[2]};
            return true;
        }
        case Opcode::type_structure:
        {
            if (instruction.size() < 2)
            {
                return false;
            }
            SpirvType type{.kind = SpirvType::Kind::structure};
            type.members.assign(instruction.begin() + 2, instruction.end());
            module.types[instruction[1]] = std::move(type);
            return true;
        }
        case Opcode::type_pointer:
        {
            if (instruction.size() < 4)
            {
                return false;
            }
            module.types[instruction[1]] = {
                .kind = SpirvType::Kind::pointer, .pointee_type = instruction[3], .storage_class = instruction[2]};
            return true;
        }
        case Opcode::constant:
        {
            if (instruction.size() < 4)
            {
                return false;
            }
            const u64 low{instruction[3]};
            const u64 high{instruction.size() > 4 ? instruction[4] : 0};
            module.constants[instruction[2]] = low | (high << 32);
            return true;
        }
        case Opcode::variable:
        {
            if (instruction.size() < 4)
            {
                return false;
            }
            module.variables[instruction[2]] = {.type_id = instruction[1], .storage_class = instruction[3]};
            return true;
        }
        default: return true;
    }
}

}

auto read_spirv(const std::span<const u32> words) -> std::expected<SpirvModule, SpirvError>
{
    if (words.size() < 5)
    {
        return std::unexpected{SpirvError::too_short};
    }
    if (words[0] != spirv_magic)
    {
        return std::unexpected{SpirvError::bad_magic};
    }

    SpirvModule module{};
    for (std::size_t offset{5}; offset < words.size();)
    {
        const u32 header{words[offset]};
        const u32 word_count{header >> 16};
        if (!word_count || word_count > words.size() - offset)
        {
            return std::unexpected{SpirvError::damaged_instruction};
        }
        if (!parse_instruction(words.subspan(offset, word_count), module))
        {
            return std::unexpected{SpirvError::damaged_instruction};
        }
        offset += word_count;
    }
    return module;
}

}
