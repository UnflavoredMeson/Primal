// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Content/EngineShaderBlob.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

using namespace primal;

TEST_SUITE_BEGIN("engine shader blob");

namespace
{

auto make_record(const std::span<const u8> byte_code, const u8 hash_value) -> std::vector<u64>
{
    const u64 record_size{content::CompiledShader::buffer_size(byte_code.size())};
    const u64 padded_size{(record_size + 7) & ~u64{7}};
    std::vector<u64> record(static_cast<std::size_t>(padded_size / sizeof(u64)), 0);
    auto *const bytes{reinterpret_cast<u8 *>(record.data())};
    const u64 byte_code_size{byte_code.size()};
    std::memcpy(bytes, &byte_code_size, sizeof(byte_code_size));
    for (u32 i{0}; i < content::CompiledShader::hash_length; ++i)
    {
        bytes[sizeof(byte_code_size) + i] = static_cast<u8>(hash_value + i);
    }
    std::memcpy(
        bytes + sizeof(byte_code_size) + content::CompiledShader::hash_length, byte_code.data(), byte_code.size());
    return record;
}

auto shader_pointer(const std::vector<u64> &record) -> content::compiled_shader_ptr
{
    return reinterpret_cast<content::compiled_shader_ptr>(record.data());
}

auto make_records() -> std::array<std::vector<u64>, 3>
{
    constexpr std::array<u8, 1> first{0x11};
    constexpr std::array<u8, 8> second{0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27};
    constexpr std::array<u8, 13> third{0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c};
    return {make_record(first, 1), make_record(second, 2), make_record(third, 3)};
}

auto write_u32(std::vector<u8> &blob, const std::size_t offset, const u32 value) -> void
{
    std::memcpy(blob.data() + offset, &value, sizeof(value));
}

auto write_u64(std::vector<u8> &blob, const std::size_t offset, const u64 value) -> void
{
    std::memcpy(blob.data() + offset, &value, sizeof(value));
}

auto read_blob(
    const std::span<const u8> blob,
    const std::span<content::compiled_shader_ptr> shaders,
    std::vector<u64> &aligned_storage) -> std::expected<void, content::engine_shader_blob::BlobError>
{
    aligned_storage.resize((blob.size() + sizeof(u64) - 1) / sizeof(u64));
    if (!blob.empty())
    {
        std::memcpy(aligned_storage.data(), blob.data(), blob.size());
    }
    return content::engine_shader_blob::read(
        std::span<const u8>{reinterpret_cast<const u8 *>(aligned_storage.data()), blob.size()}, shaders);
}

}

TEST_CASE("a written blob reads back")
{
    const auto records{make_records()};
    const std::array<content::compiled_shader_ptr, 3> input{
        shader_pointer(records[0]), shader_pointer(records[1]), shader_pointer(records[2])};
    const std::vector<u8> blob{content::engine_shader_blob::write(input)};
    std::array<content::compiled_shader_ptr, 3> output{};
    std::vector<u64> aligned_storage;

    REQUIRE(read_blob(blob, output, aligned_storage));
    for (u32 i{0}; i < input.size(); ++i)
    {
        REQUIRE(output[i] != nullptr);
        CHECK(reinterpret_cast<std::uintptr_t>(output[i]) % content::engine_shader_blob::record_alignment == 0);
        CHECK(output[i]->byte_code_size() == input[i]->byte_code_size());
        CHECK(std::memcmp(output[i]->hash(), input[i]->hash(), content::CompiledShader::hash_length) == 0);
        CHECK(std::memcmp(output[i]->byte_code(), input[i]->byte_code(), input[i]->byte_code_size()) == 0);
    }
}

TEST_CASE("a damaged engine shader blob is refused")
{
    const auto records{make_records()};
    const std::array<content::compiled_shader_ptr, 3> input{
        shader_pointer(records[0]), shader_pointer(records[1]), shader_pointer(records[2])};
    const std::vector<u8> blob{content::engine_shader_blob::write(input)};
    std::array<content::compiled_shader_ptr, 3> output{};
    std::vector<u64> aligned_storage;

    SUBCASE("every truncation is rejected and clears the output")
    {
        for (std::size_t size{0}; size < blob.size(); ++size)
        {
            output.fill(input[0]);
            CHECK_FALSE(read_blob(std::span<const u8>{blob.data(), size}, output, aligned_storage));
            CHECK(std::ranges::all_of(output, [](const auto *const shader) { return shader == nullptr; }));
        }
    }
    SUBCASE("trailing bytes are rejected")
    {
        std::vector<u8> damaged{blob};
        damaged.emplace_back(0);
        CHECK(
            read_blob(damaged, output, aligned_storage).error() ==
            content::engine_shader_blob::BlobError::damaged_record);
    }
    SUBCASE("bad magic is rejected")
    {
        std::vector<u8> damaged{blob};
        write_u32(damaged, 0, 0);
        CHECK(
            read_blob(damaged, output, aligned_storage).error() ==
            content::engine_shader_blob::BlobError::not_a_shader_blob);
    }
    SUBCASE("the old version is rejected")
    {
        std::vector<u8> damaged{blob};
        write_u32(damaged, sizeof(u32), 1);
        CHECK(
            read_blob(damaged, output, aligned_storage).error() ==
            content::engine_shader_blob::BlobError::wrong_version);
    }
    SUBCASE("a different shader count is rejected")
    {
        std::array<content::compiled_shader_ptr, 2> wrong_count{};
        CHECK(
            read_blob(blob, wrong_count, aligned_storage).error() ==
            content::engine_shader_blob::BlobError::wrong_shader_count);
    }
    SUBCASE("zero record size is rejected")
    {
        std::vector<u8> damaged{blob};
        write_u64(damaged, sizeof(content::engine_shader_blob::Header), 0);
        CHECK(
            read_blob(damaged, output, aligned_storage).error() ==
            content::engine_shader_blob::BlobError::damaged_record);
    }
    SUBCASE("oversized record size is rejected")
    {
        std::vector<u8> damaged{blob};
        write_u64(damaged, sizeof(content::engine_shader_blob::Header), std::numeric_limits<u64>::max());
        CHECK(
            read_blob(damaged, output, aligned_storage).error() ==
            content::engine_shader_blob::BlobError::damaged_record);
    }
    SUBCASE("non-zero padding is rejected")
    {
        std::vector<u8> damaged{blob};
        damaged[sizeof(content::engine_shader_blob::Header) + sizeof(u64) + content::CompiledShader::hash_length + 1] =
            1;
        CHECK(
            read_blob(damaged, output, aligned_storage).error() ==
            content::engine_shader_blob::BlobError::damaged_record);
    }
    SUBCASE("an unaligned blob is rejected")
    {
        std::vector<u64> aligned((blob.size() + 1 + sizeof(u64) - 1) / sizeof(u64));
        auto *const unaligned{reinterpret_cast<u8 *>(aligned.data()) + 1};
        std::memcpy(unaligned, blob.data(), blob.size());
        CHECK(
            content::engine_shader_blob::read(std::span<const u8>{unaligned, blob.size()}, output).error() ==
            content::engine_shader_blob::BlobError::misaligned);
    }
}

TEST_CASE("write with a null record returns nothing")
{
    const std::array<content::compiled_shader_ptr, 1> input{nullptr};
    CHECK(content::engine_shader_blob::write(input).empty());
}

TEST_SUITE_END();
