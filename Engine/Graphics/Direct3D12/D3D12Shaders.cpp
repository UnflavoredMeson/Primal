// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12Shaders.h"

#include "Content/ContentLoader.h"
#include "Content/ContentToEngine.h"
#include "Content/EngineShaderBlob.h"
#include "D3D12Core.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace primal::graphics::d3d12::shaders
{
namespace
{

// Each element in this array points to an offset withing the shaders blob.
content::compiled_shader_ptr engine_shaders[EngineShader::count]{};

// This is a chunk of memory that contains all compiled engine shaders.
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
    assert(
        reinterpret_cast<std::uintptr_t>(engine_shaders_blob.get()) % content::engine_shader_blob::record_alignment ==
        0);
    const auto shader_blob{std::span<const u8>{engine_shaders_blob.get(), static_cast<std::size_t>(load_result->size)}};
    const auto read_result{content::engine_shader_blob::read(shader_blob, engine_shaders)};
    if (!read_result)
    {
        engine_shaders_blob.reset();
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
    for (u32 i{0}; i < EngineShader::count; ++i)
    {
        engine_shaders[i] = {};
    }
    engine_shaders_blob.reset();
}

auto reload() -> bool
{
    auto load_result{content::load_engine_shaders(get_engine_shaders_path())};
    if (!load_result)
    {
        log::error(
            log::Category::content,
            "Engine shader reload failed: {}",
            content::load_error_message(load_result.error()));
        return false;
    }

    std::array<content::compiled_shader_ptr, EngineShader::count> replacement_shaders{};
    const std::span<const u8> shader_blob{load_result->data.get(), static_cast<std::size_t>(load_result->size)};
    const auto read_result{content::engine_shader_blob::read(shader_blob, replacement_shaders)};
    if (!read_result)
    {
        return false;
    }

    core::deferred_free(engine_shaders_blob);
    engine_shaders_blob = std::move(load_result->data);
    std::ranges::copy(replacement_shaders, engine_shaders);
    return true;
}

auto get_engine_shader(const EngineShader::Id id) -> D3D12_SHADER_BYTECODE
{
    assert(id < EngineShader::count);
    const content::compiled_shader_ptr shader{engine_shaders[std::to_underlying(id)]};
    assert(shader && shader->byte_code_size());
    return {.pShaderBytecode = shader->byte_code(), .BytecodeLength = shader->byte_code_size()};
}

}
