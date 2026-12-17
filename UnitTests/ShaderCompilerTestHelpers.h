// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Content/ContentToEngine.h"
#include "Graphics/Renderer.h"
#include "ShaderCompilation.h"
#include "Spirv.h"

#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace primal::test::shader
{

// The SPIR-V words of the compiled shader.
[[nodiscard]] inline auto compile_spirv_words(
    const std::string_view source,
    const graphics::ShaderType::Type type,
    const char *const entry_point,
    const utl::vector<std::wstring> &extra_args) -> std::optional<std::vector<u32>>
{
    const std::unique_ptr<u8[]> packed_shader{::compile_shader(
        {.file_name = nullptr, .function = entry_point, .type = type},
        const_cast<u8 *>(reinterpret_cast<const u8 *>(source.data())),
        static_cast<u32>(source.size()),
        extra_args,
        false,
        graphics::GraphicsPlatform::vulkan)};
    if (!packed_shader)
    {
        return std::nullopt;
    }

    u64 byte_code_size{0};
    std::memcpy(&byte_code_size, packed_shader.get(), sizeof(byte_code_size));
    if (!byte_code_size || byte_code_size % sizeof(u32))
    {
        return std::nullopt;
    }
    const u8 *const byte_code{packed_shader.get() + sizeof(u64) + content::CompiledShader::hash_length};
    std::vector<u32> words(static_cast<std::size_t>(byte_code_size / sizeof(u32)));
    std::memcpy(words.data(), byte_code, static_cast<std::size_t>(byte_code_size));
    return words;
}

[[nodiscard]] inline auto compile_spirv(
    const std::string_view source,
    const graphics::ShaderType::Type type,
    const char *const entry_point,
    const utl::vector<std::wstring> &extra_args) -> std::optional<shader_compiler::SpirvModule>
{
    const auto words{compile_spirv_words(source, type, entry_point, extra_args)};
    if (!words)
    {
        return std::nullopt;
    }
    auto module{shader_compiler::read_spirv(*words)};
    if (!module)
    {
        return std::nullopt;
    }
    return std::move(*module);
}

}
