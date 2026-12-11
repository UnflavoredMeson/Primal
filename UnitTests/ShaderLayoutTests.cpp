// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Platform/Platform.h"
#include "ShaderCompilerTestHelpers.h"
#include "ShaderLayoutCheck.h"

#include <doctest.h>

#include <array>
#include <string>
#include <string_view>
#include <vector>

using namespace primal;

TEST_SUITE_BEGIN("shader layout");

TEST_CASE("read_spirv refuses damaged input")
{
    const std::array<u32, 0> empty{};
    CHECK(shader_compiler::read_spirv(empty).error() == shader_compiler::SpirvError::too_short);

    std::array<u32, 5> bad_magic{0, 0, 0, 1, 0};
    CHECK(shader_compiler::read_spirv(bad_magic).error() == shader_compiler::SpirvError::bad_magic);

    std::array<u32, 6> zero_word_count{0x07230203, 0, 0, 1, 0, 0};
    CHECK(shader_compiler::read_spirv(zero_word_count).error() == shader_compiler::SpirvError::damaged_instruction);

    std::array<u32, 6> instruction_past_end{0x07230203, 0, 0, 1, 0, (2u << 16) | 17u};
    CHECK(
        shader_compiler::read_spirv(instruction_past_end).error() == shader_compiler::SpirvError::damaged_instruction);
}

TEST_CASE("the layout check reports a member at the wrong offset")
{
    constexpr std::string_view source{"struct Probe { float3 a; float b; float3 c; float d; };\n"
                                      "ConstantBuffer<Probe> cb_Probe : register(b0);\n"
                                      "RWStructuredBuffer<float> output : register(u0);\n"
                                      "[numthreads(1, 1, 1)] void EmptyCS() { output[0] = cb_Probe.a.x + cb_Probe.b + "
                                      "cb_Probe.c.x + cb_Probe.d; }\n"};
    REQUIRE(platform::set_current_directory_to_executable_path());
    utl::vector<std::wstring> arguments{};
    arguments.emplace_back(L"-fspv-preserve-bindings");
    const auto module{test::shader::compile_spirv(source, graphics::ShaderType::compute, "EmptyCS", arguments)};
    if (!module)
    {
        FAIL("SPIR-V compilation should succeed");
        return;
    }

    static constexpr shader_compiler::MemberLayout probe_members[]{
        {.name = "a", .offset = 0, .size = 12},
        {.name = "b", .offset = 12, .size = 4},
        {.name = "c", .offset = 16, .size = 12},
        {.name = "d", .offset = 28, .size = 4},
    };
    static constexpr shader_compiler::StructLayout expected{
        .name = "Probe", .usage = shader_compiler::Usage::constant_buffer, .size = 32, .members = probe_members};
    const std::vector<std::string> correct_errors{
        shader_compiler::compare_layouts(module.value(), std::span{&expected, 1})};
    std::string error_text;
    for (const std::string &error : correct_errors)
    {
        error_text += error + "; ";
    }
    CHECK_MESSAGE(correct_errors.empty(), error_text);

    static constexpr shader_compiler::MemberLayout wrong_members[]{
        {.name = "a", .offset = 0, .size = 12},
        {.name = "b", .offset = 12, .size = 4},
        {.name = "c", .offset = 20, .size = 12},
        {.name = "d", .offset = 28, .size = 4},
    };
    static constexpr shader_compiler::StructLayout wrong{
        .name = "Probe", .usage = shader_compiler::Usage::constant_buffer, .size = 32, .members = wrong_members};
    const std::vector<std::string> errors{shader_compiler::compare_layouts(module.value(), std::span{&wrong, 1})};
    for (const std::string &error : errors)
    {
        error_text += error + "; ";
    }
    REQUIRE_MESSAGE(errors.size() == 1, error_text);
    CHECK(errors[0].find("Probe::c") != std::string::npos);
}

TEST_CASE("a structured buffer stride must equal sizeof")
{
    constexpr std::string_view source{"struct Probe2 { float3 p; };\n"
                                      "StructuredBuffer<Probe2> sb : register(t0);\n"
                                      "RWStructuredBuffer<float> output : register(u0);\n"
                                      "[numthreads(1, 1, 1)] void EmptyCS() { output[0] = sb[0].p.x; }\n"};
    REQUIRE(platform::set_current_directory_to_executable_path());
    utl::vector<std::wstring> arguments{};
    arguments.emplace_back(L"-fspv-preserve-bindings");
    const auto module{test::shader::compile_spirv(source, graphics::ShaderType::compute, "EmptyCS", arguments)};
    if (!module)
    {
        FAIL("SPIR-V compilation should succeed");
        return;
    }

    static constexpr shader_compiler::MemberLayout probe_members[]{{.name = "p", .offset = 0, .size = 12}};
    static constexpr shader_compiler::StructLayout expected{
        .name = "Probe2", .usage = shader_compiler::Usage::structured_buffer, .size = 16, .members = probe_members};
    const std::vector<std::string> errors{shader_compiler::compare_layouts(module.value(), std::span{&expected, 1})};
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].find("Probe2") != std::string::npos);
}

TEST_CASE("row-major matrix size excludes padding after the final row")
{
    constexpr std::string_view source{
        "struct ProbeMatrix { row_major float2x3 transform; row_major float3x3 basis; };\n"
        "ConstantBuffer<ProbeMatrix> cb_ProbeMatrix : register(b0);\n"
        "RWStructuredBuffer<float> output : register(u0);\n"
        "[numthreads(1, 1, 1)] void EmptyCS() { output[0] = "
        "cb_ProbeMatrix.transform[0][0] + cb_ProbeMatrix.basis[0][0]; }\n"};
    REQUIRE(platform::set_current_directory_to_executable_path());
    utl::vector<std::wstring> arguments{};
    arguments.emplace_back(L"-fspv-preserve-bindings");
    const auto module{test::shader::compile_spirv(source, graphics::ShaderType::compute, "EmptyCS", arguments)};
    if (!module)
    {
        FAIL("SPIR-V compilation should succeed");
        return;
    }

    static constexpr shader_compiler::MemberLayout matrix_members[]{
        {.name = "transform", .offset = 0, .size = 28},
        {.name = "basis", .offset = 32, .size = 44},
    };
    static constexpr shader_compiler::StructLayout expected{
        .name = "ProbeMatrix", .usage = shader_compiler::Usage::constant_buffer, .size = 76, .members = matrix_members};
    const std::vector<std::string> errors{shader_compiler::compare_layouts(module.value(), std::span{&expected, 1})};
    std::string error_text;
    for (const std::string &error : errors)
    {
        error_text += error + "; ";
    }
    CHECK_MESSAGE(errors.empty(), error_text);
}

TEST_CASE("the engine's shared structs match")
{
    REQUIRE(platform::set_current_directory_to_executable_path());
    CHECK(shader_compiler::check_shared_type_layouts());
}

TEST_SUITE_END();
