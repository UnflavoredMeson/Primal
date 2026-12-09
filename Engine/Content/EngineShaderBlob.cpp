// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineShaderBlob.h"

#include "Core/Log.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace primal::content::engine_shader_blob
{
namespace
{

constexpr u64 record_header_size{sizeof(u64) + CompiledShader::hash_length};

auto report_error(const BlobError error, const char *const message) -> std::expected<void, BlobError>
{
    log::error(log::Category::content, "{}", message);
    return std::unexpected{error};
}

}

auto read(const std::span<const u8> blob, const std::span<compiled_shader_ptr> shaders)
    -> std::expected<void, BlobError>
{
    std::ranges::fill(shaders, nullptr);
    if (blob.data() != nullptr && reinterpret_cast<uintptr_t>(blob.data()) % record_alignment != 0)
    {
        return report_error(BlobError::misaligned, "Engine shader blob is not 8-byte aligned");
    }
    if (blob.size() < sizeof(Header) || blob.data() == nullptr)
    {
        return report_error(BlobError::not_a_shader_blob, "Engine shader blob has no valid header");
    }

    Header header{};
    std::memcpy(&header, blob.data(), sizeof(header));
    if (header.magic != magic_value)
    {
        return report_error(BlobError::not_a_shader_blob, "Engine shader blob has an invalid magic value");
    }
    if (header.version != current_version)
    {
        return report_error(BlobError::wrong_version, "Engine shader blob has an unsupported version");
    }
    if (header.shader_count != shaders.size())
    {
        return report_error(BlobError::wrong_shader_count, "Engine shader blob has an unexpected shader count");
    }

    std::vector<compiled_shader_ptr> parsed_shaders;
    parsed_shaders.reserve(header.shader_count);
    u64 offset{sizeof(Header)};
    for (u32 i{0}; i < header.shader_count; ++i)
    {
        if (offset > blob.size() || blob.size() - offset < record_header_size)
        {
            return report_error(BlobError::damaged_record, "Engine shader blob ends inside a shader record");
        }

        u64 byte_code_size{};
        std::memcpy(&byte_code_size, blob.data() + offset, sizeof(byte_code_size));
        const u64 remaining{blob.size() - offset};
        if (byte_code_size == 0 || byte_code_size > remaining - record_header_size)
        {
            return report_error(BlobError::damaged_record, "Engine shader blob contains an invalid shader size");
        }

        const u64 record_size{record_header_size + byte_code_size};
        const u64 padding_size{(record_alignment - record_size % record_alignment) % record_alignment};
        if (padding_size > remaining - record_size)
        {
            return report_error(BlobError::damaged_record, "Engine shader blob ends inside record padding");
        }
        const u64 padded_size{record_size + padding_size};
        if (!std::ranges::all_of(
                blob.subspan(offset + record_size, padding_size), [](const u8 value) { return value == 0; }))
        {
            return report_error(BlobError::damaged_record, "Engine shader blob has non-zero record padding");
        }

        parsed_shaders.emplace_back(reinterpret_cast<compiled_shader_ptr>(blob.data() + offset));
        offset += padded_size;
    }
    if (offset != blob.size())
    {
        return report_error(BlobError::damaged_record, "Engine shader blob has trailing data");
    }

    std::ranges::copy(parsed_shaders, shaders.begin());
    return {};
}

auto write(const std::span<const compiled_shader_ptr> shaders) -> std::vector<u8>
{
    if (shaders.size() > std::numeric_limits<u32>::max())
    {
        return {};
    }

    u64 blob_size{sizeof(Header)};
    for (const compiled_shader_ptr shader : shaders)
    {
        if (shader == nullptr || shader->byte_code_size() == 0)
        {
            return {};
        }
        const u64 byte_code_size{shader->byte_code_size()};
        if (byte_code_size > std::numeric_limits<u64>::max() - record_header_size)
        {
            return {};
        }
        const u64 record_size{record_header_size + byte_code_size};
        if (record_size > std::numeric_limits<u64>::max() - (record_alignment - 1))
        {
            return {};
        }
        const u64 padded_size{(record_size + record_alignment - 1) & ~(record_alignment - 1)};
        if (blob_size > std::numeric_limits<u64>::max() - padded_size)
        {
            return {};
        }
        blob_size += padded_size;
    }
    if (blob_size > std::numeric_limits<std::size_t>::max())
    {
        return {};
    }

    std::vector<u8> blob(static_cast<std::size_t>(blob_size), 0);
    const Header header{
        .magic = magic_value,
        .version = current_version,
        .shader_count = static_cast<u32>(shaders.size()),
        .reserved = 0,
    };
    std::memcpy(blob.data(), &header, sizeof(header));

    u64 offset{sizeof(Header)};
    for (const compiled_shader_ptr shader : shaders)
    {
        const u64 byte_code_size{shader->byte_code_size()};
        std::memcpy(blob.data() + offset, &byte_code_size, sizeof(byte_code_size));
        std::memcpy(blob.data() + offset + sizeof(byte_code_size), shader->hash(), CompiledShader::hash_length);
        std::memcpy(
            blob.data() + offset + record_header_size, shader->byte_code(), static_cast<std::size_t>(byte_code_size));
        const u64 record_size{record_header_size + byte_code_size};
        offset += (record_size + record_alignment - 1) & ~(record_alignment - 1);
    }
    return blob;
}

}
