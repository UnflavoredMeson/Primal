// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12Shaders.h"

#include "Content/ContentLoader.h"
#include "Content/ContentToEngine.h"

namespace primal::graphics::d3d12::shaders
{
namespace
{

// Each element in this array points to an offset withing the shaders blob.
content::compiled_shader_ptr engine_shaders[engine_shader::count]{};

// This is a chunk of memory that contains all compiled engine shaders.
// The blob is an array of shader byte code consisting of a u64 size and
// an array of bytes.
std::unique_ptr<u8[]> engine_shaders_blob{};

auto load_engine_shaders() -> std::expected<void, content::LoadError>
{
    assert(!engine_shaders_blob);
    auto load_result{content::load_engine_shaders(get_engine_shaders_path())};
    if (!load_result)
    {
        log::error(
            log::Category::content,
            "Engine shader loading failed: {}",
            content::load_error_message(load_result.error()));
        return std::unexpected{load_result.error()};
    }

    engine_shaders_blob = std::move(load_result->data);
    const u64 size{load_result->size};

    u64 offset{0};
    u32 index{0};
    while (offset < size)
    {
        if (index >= engine_shader::count)
        {
            log::error(log::Category::d3d12, "Engine shader blob contains more shaders than expected");
            return std::unexpected{content::LoadError::invalid_shader_blob};
        }
        constexpr u64 shader_header_size{sizeof(u64) + content::CompiledShader::hash_length};
        if (size - offset < shader_header_size)
        {
            log::error(log::Category::d3d12, "Engine shader blob ends inside a shader header");
            return std::unexpected{content::LoadError::invalid_shader_blob};
        }
        content::compiled_shader_ptr &shader{engine_shaders[index]};
        assert(!shader);
        if (shader)
        {
            return std::unexpected{content::LoadError::invalid_shader_blob};
        }
        shader = reinterpret_cast<const content::compiled_shader_ptr>(&engine_shaders_blob[offset]);
        const u64 byte_code_size{shader->byte_code_size()};
        if (!byte_code_size || byte_code_size > size - offset - shader_header_size)
        {
            log::error(log::Category::d3d12, "Engine shader blob contains an invalid shader size");
            return std::unexpected{content::LoadError::invalid_shader_blob};
        }
        const u64 shader_size{content::CompiledShader::buffer_size(byte_code_size)};
        offset += shader_size;
        ++index;
    }
    if (offset != size || index != engine_shader::count)
    {
        log::error(log::Category::d3d12, "Engine shader blob does not contain the expected shaders");
        return std::unexpected{content::LoadError::invalid_shader_blob};
    }

    return {};
}

}

auto initialize() -> bool
{
    return load_engine_shaders().has_value();
}

auto shutdown() -> void
{
    for (u32 i{0}; i < engine_shader::count; ++i)
    {
        engine_shaders[i] = {};
    }
    engine_shaders_blob.reset();
}

auto get_engine_shader(const engine_shader::id id) -> D3D12_SHADER_BYTECODE
{
    assert(id < engine_shader::count);
    const content::compiled_shader_ptr shader{engine_shaders[id]};
    assert(shader && shader->byte_code_size());
    return {.pShaderBytecode = shader->byte_code(), .BytecodeLength = shader->byte_code_size()};
}

}
