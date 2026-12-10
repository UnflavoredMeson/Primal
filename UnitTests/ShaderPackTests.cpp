// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PrimitiveTypes.h"
#include "Content/ContentToEngine.h"

#include <doctest.h>

#include <array>
#include <cstring>
#include <limits>
#include <span>
#include <utility>
#include <vector>

import primal.shader_pack;

using namespace primal;
namespace sp = primal::content::shader_pack;

namespace
{

[[nodiscard]] auto record(const u8 byte_code, const u8 hash_byte = 0) -> std::vector<u8>
{
    constexpr u64 code_size{4};
    std::vector<u8> bytes(static_cast<std::size_t>(content::CompiledShader::buffer_size(code_size)));
    std::memcpy(bytes.data(), &code_size, sizeof(code_size));
    std::memset(bytes.data() + sizeof(code_size), hash_byte, content::CompiledShader::hash_length);
    std::memset(bytes.data() + content::CompiledShader::buffer_size(0), byte_code, code_size);
    return bytes;
}

[[nodiscard]] auto make_groups(const bool both_backends = true) -> std::vector<sp::GroupData>
{
    static const std::array<std::vector<u8>, 6> records{
        record(0x10, 0x20),
        record(0x11, 0x21),
        record(0x12, 0x22),
        record(0x20, 0x30),
        record(0x21, 0x31),
        record(0x22, 0x32)};
    const auto span_of = [](const std::size_t index) { return std::span<const u8>{records[index]}; };

    sp::GroupData vertex{
        .name = "Vertex",
        .type = graphics::ShaderType::vertex,
        .keys = {0, 3},
        .shaders = {},
    };
    vertex.shaders[0] = {span_of(0), span_of(1)};
    if (both_backends)
    {
        vertex.shaders[1] = {span_of(3), span_of(4)};
    }

    sp::GroupData pixel_group{
        .name = "Pixel",
        .type = graphics::ShaderType::pixel,
        .keys = {u32_invalid_id},
        .shaders = {},
    };
    pixel_group.shaders[0] = {span_of(2)};
    if (both_backends)
    {
        pixel_group.shaders[1] = {span_of(5)};
    }
    return {std::move(vertex), std::move(pixel_group)};
}

class AlignedPack
{
  public:
    explicit AlignedPack(const std::span<const u8> bytes)
        : _storage((bytes.size() + sizeof(u64) - 1) / sizeof(u64))
        , _size{bytes.size()}
    {
        if (!bytes.empty())
        {
            std::memcpy(_storage.data(), bytes.data(), bytes.size());
        }
    }

    [[nodiscard]] auto bytes() const -> std::span<const u8>
    {
        return {_storage.empty() ? nullptr : reinterpret_cast<const u8 *>(_storage.data()), _size};
    }

  private:
    std::vector<u64> _storage;
    std::size_t _size;
};

[[nodiscard]] auto byte_code(const u8 *const shader) -> u8
{
    return reinterpret_cast<content::compiled_shader_ptr>(shader)->byte_code()[0];
}

}

TEST_SUITE_BEGIN("shader pack");

TEST_CASE("a pack is read back for each backend in it")
{
    const std::vector<sp::GroupData> groups{make_groups()};
    const std::vector<u8> bytes{sp::write(groups)};
    REQUIRE(bytes.size() > sizeof(sp::Header));
    CHECK(std::memcmp(bytes.data(), "PSHP", 4) == 0);
    CHECK(bytes.size() % sp::alignment == 0);

    for (const graphics::GraphicsPlatform platform :
         {graphics::GraphicsPlatform::direct3d12, graphics::GraphicsPlatform::vulkan})
    {
        const AlignedPack pack{bytes};
        std::vector<sp::Group> parsed;
        REQUIRE(sp::read(pack.bytes(), platform, parsed));
        REQUIRE(parsed.size() == 2);
        CHECK(parsed[0].name == "Vertex");
        CHECK(parsed[0].type == graphics::ShaderType::vertex);
        CHECK(parsed[0].keys == (std::vector<u32>{0, 3}));
        REQUIRE(parsed[0].shaders.size() == 2);
        CHECK(byte_code(parsed[0].shaders[0]) == (platform == graphics::GraphicsPlatform::vulkan ? 0x20 : 0x10));
        CHECK(byte_code(parsed[0].shaders[1]) == (platform == graphics::GraphicsPlatform::vulkan ? 0x21 : 0x11));
        CHECK(parsed[1].name == "Pixel");
        CHECK(parsed[1].type == graphics::ShaderType::pixel);
        CHECK(parsed[1].keys == std::vector<u32>{u32_invalid_id});
        REQUIRE(parsed[1].shaders.size() == 1);
        CHECK(byte_code(parsed[1].shaders[0]) == (platform == graphics::GraphicsPlatform::vulkan ? 0x22 : 0x12));
    }
}

TEST_CASE("a pack without the backend asked for is refused")
{
    const std::vector<u8> bytes{sp::write(make_groups(false))};
    const AlignedPack pack{bytes};
    std::vector<sp::Group> parsed;
    const auto result{sp::read(pack.bytes(), graphics::GraphicsPlatform::vulkan, parsed)};
    REQUIRE_FALSE(result);
    CHECK(result.error() == content::ShaderPackError::platform_missing);
    CHECK(parsed.empty());
}

TEST_CASE("inconsistent groups are not written")
{
    SUBCASE("no groups")
    {
        CHECK(sp::write({}).empty());
    }
    SUBCASE("no backend")
    {
        std::vector<sp::GroupData> groups{make_groups(false)};
        for (sp::GroupData &group : groups)
        {
            group.shaders[0].clear();
        }
        CHECK(sp::write(groups).empty());
    }
    SUBCASE("record count differs from key count")
    {
        std::vector<sp::GroupData> groups{make_groups()};
        groups[0].shaders[0].pop_back();
        CHECK(sp::write(groups).empty());
    }
    SUBCASE("malformed record")
    {
        std::vector<u8> malformed{record(0x10)};
        malformed.pop_back();
        std::vector<sp::GroupData> groups{make_groups()};
        groups[0].shaders[0][0] = malformed;
        CHECK(sp::write(groups).empty());
    }
    SUBCASE("different backend sets")
    {
        std::vector<sp::GroupData> groups{make_groups()};
        groups[1].shaders[1].clear();
        CHECK(sp::write(groups).empty());
    }
}

TEST_CASE("a damaged pack is refused")
{
    const std::vector<u8> bytes{sp::write(make_groups())};
    REQUIRE_FALSE(bytes.empty());

    for (std::size_t size{0}; size < bytes.size(); ++size)
    {
        const AlignedPack truncated{std::span{bytes}.first(size)};
        std::vector<sp::Group> parsed;
        CHECK_FALSE(sp::read(truncated.bytes(), graphics::GraphicsPlatform::direct3d12, parsed));
        CHECK(parsed.empty());
    }

    const auto rejects = [](std::vector<u8> damaged)
    {
        const AlignedPack pack{damaged};
        std::vector<sp::Group> parsed;
        const auto result{sp::read(pack.bytes(), graphics::GraphicsPlatform::direct3d12, parsed)};
        CHECK_FALSE(result);
        CHECK(parsed.empty());
    };

    auto trailing{bytes};
    trailing.resize(trailing.size() + sp::alignment, 0);
    rejects(std::move(trailing));
    auto bad_magic{bytes};
    bad_magic[0] = 0;
    rejects(std::move(bad_magic));
    auto bad_version{bytes};
    const u32 unsupported_version{sp::current_version + 1};
    std::memcpy(bad_version.data() + sizeof(u32), &unsupported_version, sizeof(unsupported_version));
    rejects(std::move(bad_version));
    auto excessive_group_count{bytes};
    const u32 too_many_groups{u32_invalid_id};
    std::memcpy(excessive_group_count.data() + 2 * sizeof(u32), &too_many_groups, sizeof(too_many_groups));
    rejects(std::move(excessive_group_count));
    auto zero_record_size{bytes};
    const u64 zero{0};
    std::memcpy(zero_record_size.data() + 48, &zero, sizeof(zero));
    rejects(std::move(zero_record_size));
    auto huge_record_size{bytes};
    const u64 huge{std::numeric_limits<u64>::max()};
    std::memcpy(huge_record_size.data() + 48, &huge, sizeof(huge));
    rejects(std::move(huge_record_size));

    std::vector<u8> unaligned(bytes.size() + 1);
    std::memcpy(unaligned.data() + 1, bytes.data(), bytes.size());
    std::vector<sp::Group> parsed;
    const auto misaligned{sp::read(
        std::span<const u8>{unaligned.data() + 1, bytes.size()}, graphics::GraphicsPlatform::direct3d12, parsed)};
    REQUIRE_FALSE(misaligned);
    CHECK(misaligned.error() == content::ShaderPackError::misaligned);
    CHECK(parsed.empty());
}

TEST_CASE("add_shader_pack adds one shader group per pack group")
{
    const std::vector<u8> bytes{sp::write(make_groups())};
    const AlignedPack pack{bytes};
    std::vector<content::ShaderPackGroup> groups;
    REQUIRE(content::add_shader_pack(pack.bytes(), graphics::GraphicsPlatform::direct3d12, groups));
    REQUIRE(groups.size() == 2);
    CHECK(groups[0].name == "Vertex");
    CHECK(groups[1].name == "Pixel");
    CHECK(byte_code(reinterpret_cast<const u8 *>(content::get_shader(groups[0].id, 0))) == 0x10);
    CHECK(byte_code(reinterpret_cast<const u8 *>(content::get_shader(groups[0].id, 3))) == 0x11);
    CHECK(byte_code(reinterpret_cast<const u8 *>(content::get_shader(groups[1].id, u32_invalid_id))) == 0x12);
    for (const content::ShaderPackGroup &group : groups)
    {
        content::remove_shader_group(group.id);
    }
}

TEST_CASE("a damaged pack adds no shader groups")
{
    std::vector<content::ShaderPackGroup> groups{{.name = "stale"}};
    const std::array<u8, 8> bytes{};
    const auto result{content::add_shader_pack(bytes, graphics::GraphicsPlatform::direct3d12, groups)};
    CHECK_FALSE(result);
    CHECK(groups.empty());
}

TEST_CASE("only vertex shaders have a variant per vertex format")
{
    CHECK(content::shader_variant_key(graphics::ShaderType::vertex, 3) == 3);
    CHECK(content::shader_variant_key(graphics::ShaderType::vertex, 0) == 0);
    CHECK(content::shader_variant_key(graphics::ShaderType::pixel, 3) == u32_invalid_id);
    CHECK(content::shader_variant_key(graphics::ShaderType::compute, 0) == u32_invalid_id);
}

TEST_SUITE_END();
