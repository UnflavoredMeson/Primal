// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"
#include "ContentToEngine.h"

#include <expected>
#include <span>
#include <vector>

namespace primal::content::engine_shader_blob
{

struct Header
{
    u32 magic;
    u32 version;
    u32 shader_count;
    u32 reserved;
};

inline constexpr u32 magic_value{0x42485350};
inline constexpr u32 current_version{2};
inline constexpr u64 record_alignment{8};
static_assert(sizeof(Header) % record_alignment == 0);

enum class BlobError : u8
{
    not_a_shader_blob,
    wrong_version,
    wrong_shader_count,
    damaged_record,
    misaligned,
};

[[nodiscard]] PRIMAL_API auto read(std::span<const u8> blob, std::span<compiled_shader_ptr> shaders)
    -> std::expected<void, BlobError>;
[[nodiscard]] PRIMAL_API auto write(std::span<const compiled_shader_ptr> shaders) -> std::vector<u8>;

}
