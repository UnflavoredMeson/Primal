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

auto load_engine_shaders() -> bool
{
    assert(!engine_shaders_blob);
    u64 size{0};
    bool result{content::load_engine_shaders(get_engine_shaders_path(), engine_shaders_blob, size)};
    assert(engine_shaders_blob && size);

    u64 offset{0};
    u32 index{0};
    while (offset < size && result)
    {
        assert(index < engine_shader::count);
        content::compiled_shader_ptr &shader{engine_shaders[index]};
        assert(!shader);
        result &= index < engine_shader::count && !shader;
        if (!result)
        {
            break;
        }
        shader = reinterpret_cast<const content::compiled_shader_ptr>(&engine_shaders_blob[offset]);
        offset += shader->buffer_size();
        ++index;
    }
    assert(offset == size && index == engine_shader::count);

    return result;
}

}

auto initialize() -> bool
{
    return load_engine_shaders();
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
    return {shader->byte_code(), shader->byte_code_size()};
}

}
