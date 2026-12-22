// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Content/EngineShaderBlob.h"
#include "Graphics/Renderer.h"
#include "Graphics/Shaders/EngineShaders.h"
#include "Graphics/Shaders/ShaderBindings.h"
#include "Platform/Platform.h"
#include "ShaderCompilation.h"
#include "ShaderCompilerTestHelpers.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

import primal.shader_pack;

using namespace primal;
namespace shader_pack = primal::content::shader_pack;

TEST_SUITE_BEGIN("shader compiler");

namespace
{

auto set_executable_directory() -> void
{
    REQUIRE(platform::set_current_directory_to_executable_path());
}

auto shader_output_path() -> std::filesystem::path
{
    return std::filesystem::path{graphics::get_engine_shaders_path(graphics::GraphicsPlatform::vulkan)};
}

struct RestoreTimestamp
{
    std::filesystem::path path;
    std::filesystem::file_time_type timestamp;

    ~RestoreTimestamp()
    {
        std::error_code ec;
        std::filesystem::last_write_time(path, timestamp, ec);
    }
};

struct TemporaryDirectory
{
    std::filesystem::path path{
        std::filesystem::current_path() /
        ("shader-compiler-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};

    TemporaryDirectory()
    {
        CHECK(std::filesystem::create_directory(path));
    }

    ~TemporaryDirectory()
    {
        std::error_code ec;
        static_cast<void>(std::filesystem::remove_all(path, ec));
    }
};

auto read_file(const std::filesystem::path &path) -> std::vector<u8>
{
    std::ifstream file{path, std::ios::binary};
    if (!file)
    {
        return {};
    }
    file.seekg(0, std::ios::end);
    const std::streamoff file_size{file.tellg()};
    if (file_size < 0)
    {
        return {};
    }
    std::vector<u8> contents(static_cast<std::size_t>(file_size));
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char *>(contents.data()), static_cast<std::streamsize>(file_size));
    return file ? contents : std::vector<u8>{};
}

auto write_text_file(const std::filesystem::path &path, const std::string_view text) -> bool
{
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    if (!file)
    {
        return false;
    }
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(file.flush());
}

}

TEST_CASE("hash_byte_code matches known FNV-1a 128 values")
{
    constexpr std::array<u8, 16> empty_hash{
        0x8d, 0xc5, 0x95, 0x62, 0x75, 0x21, 0xb8, 0x62, 0x42, 0x01, 0xbb, 0x07, 0x2e, 0x27, 0x62, 0x6c};
    constexpr std::array<u8, 1> a{'a'};
    constexpr std::array<u8, 16> a_hash{
        0x64, 0x89, 0x4a, 0x4e, 0x70, 0x2b, 0x91, 0x78, 0xaf, 0x8c, 0x1a, 0x6f, 0x69, 0xcb, 0x28, 0xd2};

    CHECK(hash_byte_code({}) == empty_hash);
    CHECK(hash_byte_code(a) == a_hash);
}

TEST_CASE("the SPIR-V binding arguments follow ShaderBindings.h")
{
    constexpr std::array<std::wstring_view, 18> expected{
        L"-fvk-b-shift",
        L"0",
        L"0",
        L"-fvk-t-shift",
        L"100",
        L"0",
        L"-fvk-u-shift",
        L"200",
        L"0",
        L"-fvk-s-shift",
        L"300",
        L"0",
        L"-fvk-bind-resource-heap",
        L"2",
        L"1",
        L"-fvk-bind-sampler-heap",
        L"0",
        L"1"};
    const utl::vector<std::wstring> arguments{spirv_binding_arguments()};

    REQUIRE(arguments.size() == expected.size());
    for (std::size_t i{0}; i < expected.size(); ++i)
    {
        CHECK(arguments[i] == expected[i]);
    }
}

TEST_CASE("a t register lands at binding 100 plus its register index")
{
    constexpr std::string_view source{"Texture2D<float4> t : register(t3);\n"
                                      "float4 main() : SV_Target { return t.Load(int3(0,0,0)); }\n"};
    set_executable_directory();
    const utl::vector<std::wstring> arguments{};
    const auto module{test::shader::compile_spirv(source, graphics::ShaderType::pixel, "main", arguments)};
    if (!module)
    {
        FAIL("SPIR-V compilation should succeed");
        return;
    }
    const shader_compiler::SpirvModule &spirv_module{module.value()};

    std::optional<u32> texture_id;
    for (const auto &[id, name] : spirv_module.names)
    {
        if (name == "t" && spirv_module.variables.contains(id))
        {
            texture_id = id;
            break;
        }
    }
    if (!texture_id)
    {
        FAIL("SPIR-V texture id should be present");
        return;
    }
    const auto decoration{spirv_module.decorations.find(texture_id.value())};
    if (decoration == spirv_module.decorations.end())
    {
        FAIL("SPIR-V texture binding should be present");
        return;
    }
    CHECK(decoration->second.binding == 103);
    CHECK(decoration->second.descriptor_set == graphics::shader_bindings::root_descriptor_set);
}

TEST_CASE("compile_shaders writes shaders.bin and its key")
{
    set_executable_directory();
    REQUIRE(compile_shaders(graphics::GraphicsPlatform::vulkan));

    const std::filesystem::path output{shader_output_path()};
    std::filesystem::path key_path{output};
    key_path += ".key";
    REQUIRE(std::filesystem::exists(output));
    REQUIRE(std::filesystem::exists(key_path));
    const std::vector<u8> bytes{read_file(output)};
    REQUIRE(!bytes.empty());

    std::vector<u64> aligned((bytes.size() + sizeof(u64) - 1) / sizeof(u64));
    std::memcpy(aligned.data(), bytes.data(), bytes.size());
    std::array<content::compiled_shader_ptr, graphics::EngineShader::count> shaders{};
    const auto parsed{content::engine_shader_blob::read(
        std::span<const u8>{reinterpret_cast<const u8 *>(aligned.data()), bytes.size()}, shaders)};
    REQUIRE(parsed);
    for (const content::compiled_shader_ptr shader : shaders)
    {
        REQUIRE(shader != nullptr);
        REQUIRE(shader->byte_code_size() >= sizeof(u32));
        u32 spirv_magic{};
        std::memcpy(&spirv_magic, shader->byte_code(), sizeof(spirv_magic));
        CHECK(spirv_magic == 0x07230203);
    }
    std::ifstream key_file{key_path};
    std::string key;
    REQUIRE(std::getline(key_file, key));
    CHECK(key.size() == 32);
}

TEST_CASE("compile_shaders is a no-op when nothing changed")
{
    set_executable_directory();
    REQUIRE(compile_shaders(graphics::GraphicsPlatform::vulkan));
    const auto output{shader_output_path()};
    const auto original_time{std::filesystem::last_write_time(output)};

    REQUIRE(compile_shaders(graphics::GraphicsPlatform::vulkan));
    CHECK(std::filesystem::last_write_time(output) == original_time);
}

TEST_CASE("compile_shaders recompiles when an include is newer")
{
    set_executable_directory();
    const auto output{shader_output_path()};
    REQUIRE(compile_shaders(graphics::GraphicsPlatform::vulkan));
    const auto original_output_time{std::filesystem::last_write_time(output)};
    const auto include_path{engine_shader_source_path() / "CommonFunctions.hlsli"};
    const auto original_include_time{std::filesystem::last_write_time(include_path)};
    const RestoreTimestamp restore{.path = include_path, .timestamp = original_include_time};
    const auto new_include_time{std::max(
        std::filesystem::file_time_type::clock::now() + std::chrono::seconds{2},
        original_output_time + std::chrono::seconds{2})};
    std::filesystem::last_write_time(include_path, new_include_time);

    REQUIRE(compile_shaders(graphics::GraphicsPlatform::vulkan));
    CHECK(std::filesystem::last_write_time(output) > original_output_time);
}

TEST_CASE("compile_shaders recompiles when the key differs")
{
    set_executable_directory();
    const auto output{shader_output_path()};
    REQUIRE(compile_shaders(graphics::GraphicsPlatform::vulkan));
    std::filesystem::path key_path{output};
    key_path += ".key";
    {
        std::ofstream key_file{key_path, std::ios::trunc};
        REQUIRE(key_file);
        key_file << "x\n";
    }

    REQUIRE(compile_shaders(graphics::GraphicsPlatform::vulkan));
    std::ifstream key_file{key_path};
    std::string key;
    REQUIRE(std::getline(key_file, key));
    CHECK(key.size() == 32);
}

TEST_CASE("a broken source compiles to nothing")
{
    set_executable_directory();
    std::string code{"this is not valid HLSL"};
    const ShaderFileInfo info{.file_name = nullptr, .function = "BrokenShader", .type = graphics::ShaderType::pixel};
    const utl::vector<std::wstring> extra_args{};

    CHECK_FALSE(compile_shader(
        info,
        reinterpret_cast<u8 *>(code.data()),
        static_cast<u32>(code.size()),
        extra_args,
        false,
        graphics::GraphicsPlatform::vulkan));
}

TEST_CASE("a failed compile leaves no key")
{
    set_executable_directory();
    const TemporaryDirectory temporary;
    const auto output{temporary.path / "out.bin"};
    std::filesystem::path key_path{output};
    key_path += ".key";
    constexpr std::array<u8, 3> old_bytes{1, 2, 3};
    REQUIRE(finish_output(output, old_bytes, "old-key"));

    begin_output(output);
    CHECK_FALSE(std::filesystem::exists(key_path));
    CHECK(std::filesystem::exists(output));

    constexpr std::array<u8, 2> new_bytes{4, 5};
    REQUIRE(finish_output(output, new_bytes, "k"));
    const std::vector<u8> expected_bytes{new_bytes.begin(), new_bytes.end()};
    CHECK(read_file(output) == expected_bytes);
    std::ifstream key_file{key_path};
    std::string key;
    REQUIRE(std::getline(key_file, key));
    CHECK(key == "k");
}

TEST_CASE("a shader pack is compiled once and again when a source changes")
{
    set_executable_directory();
    const TemporaryDirectory temporary;
    const std::filesystem::path manifest{temporary.path / "pack.shaders"};
    const std::filesystem::path source{temporary.path / "pack.hlsl"};
    const std::filesystem::path pack{temporary.path / "pack.shaderpack"};
    constexpr std::string_view manifest_text{"group PackTest compute pack.hlsl PackTestCS\n    variant none\n"};
    constexpr std::string_view source_text{"#include \"Common.hlsli\"\n"
                                           "RWStructuredBuffer<uint> output : register(u0);\n"
                                           "[numthreads(1, 1, 1)] void PackTestCS() { output[0] = 1; }\n"};
    REQUIRE(write_text_file(manifest, manifest_text));
    REQUIRE(write_text_file(source, source_text));

    constexpr std::array platforms{graphics::GraphicsPlatform::vulkan};
    REQUIRE(compile_shader_pack(manifest, pack, platforms));
    const std::filesystem::file_time_type first_pack_time{std::filesystem::last_write_time(pack)};
    std::filesystem::path key_path{pack};
    key_path += ".key";
    REQUIRE(std::filesystem::exists(key_path));

    REQUIRE(compile_shader_pack(manifest, pack, platforms));
    CHECK(std::filesystem::last_write_time(pack) == first_pack_time);

    const auto original_pack_time{std::filesystem::last_write_time(pack)};
    const auto older_pack_time{original_pack_time - std::chrono::seconds{2}};
    std::filesystem::last_write_time(pack, older_pack_time);
    REQUIRE(write_text_file(
        source,
        "#include \"Common.hlsli\"\n"
        "RWStructuredBuffer<uint> output : register(u0);\n"
        "[numthreads(1, 1, 1)] void PackTestCS() { output[0] = 2; }\n"));
    REQUIRE(compile_shader_pack(manifest, pack, platforms));
    CHECK(std::filesystem::last_write_time(pack) > older_pack_time);

    const std::vector<u8> bytes{read_file(pack)};
    REQUIRE(!bytes.empty());
    std::vector<shader_pack::Group> groups;
    REQUIRE(shader_pack::read(bytes, graphics::GraphicsPlatform::vulkan, groups));
    REQUIRE(groups.size() == 1);
    CHECK(groups[0].name == "PackTest");
    REQUIRE(groups[0].shaders.size() == 1);
    CHECK(groups[0].shaders[0] != nullptr);
}

TEST_CASE("a pack whose shader does not compile is not written and retries")
{
    set_executable_directory();
    const TemporaryDirectory temporary;
    const std::filesystem::path manifest{temporary.path / "pack.shaders"};
    const std::filesystem::path source{temporary.path / "pack.hlsl"};
    const std::filesystem::path pack{temporary.path / "pack.shaderpack"};
    constexpr std::string_view manifest_text{"group PackTest compute pack.hlsl PackTestCS\n    variant none\n"};
    REQUIRE(write_text_file(manifest, manifest_text));
    constexpr std::array platforms{graphics::GraphicsPlatform::vulkan};
    std::filesystem::path key_path{pack};
    key_path += ".key";

    REQUIRE(write_text_file(source, "not valid HLSL"));
    CHECK_FALSE(compile_shader_pack(manifest, pack, platforms));
    CHECK_FALSE(std::filesystem::exists(pack));
    CHECK_FALSE(std::filesystem::exists(key_path));

    REQUIRE(write_text_file(
        source,
        "#include \"Common.hlsli\"\n"
        "RWStructuredBuffer<uint> output : register(u0);\n"
        "[numthreads(1, 1, 1)] void PackTestCS() { output[0] = 1; }\n"));
    REQUIRE(compile_shader_pack(manifest, pack, platforms));
    const std::vector<u8> old_pack{read_file(pack)};
    REQUIRE(!old_pack.empty());
    REQUIRE(std::filesystem::exists(key_path));

    const auto pack_time{std::filesystem::last_write_time(pack)};
    REQUIRE(write_text_file(source, "not valid HLSL"));
    std::filesystem::last_write_time(source, pack_time + std::chrono::seconds{2});
    CHECK_FALSE(compile_shader_pack(manifest, pack, platforms));
    CHECK(std::filesystem::exists(pack));
    CHECK_FALSE(std::filesystem::exists(key_path));
    CHECK(read_file(pack) == old_pack);

    CHECK_FALSE(compile_shader_pack(manifest, pack, platforms));
    CHECK_FALSE(std::filesystem::exists(key_path));
}

#if !PRIMAL_PLATFORM_WINDOWS
TEST_CASE("direct3d12 is refused on Linux")
{
    set_executable_directory();
    CHECK(compile_shaders(graphics::GraphicsPlatform::direct3d12).error() == ShaderCompileError::unsupported_platform);
}
#endif

TEST_SUITE_END();
