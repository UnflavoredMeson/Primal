// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ShaderCompilation.h"

#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "Graphics/Renderer.h"
#include "Utilities/IOStream.h"

#include <d3d12shader.h>
#include <dxcapi.h>
#include <wrl.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

using namespace primal;
// using namespace primal::graphics::d3d12::shaders;
using namespace Microsoft::WRL;

// Assert that COM call to D3D API succeeded
#ifdef _DEBUG
#ifndef DXCall
#define DXCall(x)                                                                                                      \
    if (FAILED(x))                                                                                                     \
    {                                                                                                                  \
        log::error(log::Category::tools, "Shader compiler call failed: {}", #x);                                       \
        __debugbreak();                                                                                                \
    }
#endif
#else
#ifndef DXCall
#define DXCall(x) x
#endif
#endif

namespace
{
// Logs the compiler's output (errors and warnings) line by line: a build system reads them as they are.
auto log_compiler_output(std::string_view output, const bool failed) -> void
{
    while (!output.empty())
    {
        const size_t line_end{output.find('\n')};
        std::string_view line{output.substr(0, line_end)};
        output.remove_prefix(line_end == std::string_view::npos ? output.size() : line_end + 1);
        if (!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1);
        }
        if (line.empty())
        {
            continue;
        }

        if (failed)
        {
            log::error(log::Category::tools, "{}", line);
        }
        else
        {
            log::warning(log::Category::tools, "{}", line);
        }
    }
}

}

namespace
{
// TODO: move some of this stuff into ShaderCompiler.

struct EngineShader
{
    enum class Id : u32
    {
        fullscreen_triangle_vs = 0,
        post_process_ps,
        grid_frustums_cs,
        light_culling_cs,

        count
    };
};

struct EngineShaderInfo
{
    EngineShader::Id id;
    ShaderFileInfo info;
};

constexpr const char *shaders_source_path{"../../Engine/Graphics/Direct3D12/Shaders/"};

constexpr EngineShaderInfo engine_shader_files[]{
    {.id = EngineShader::Id::fullscreen_triangle_vs,
     .info =
         {.file_name = "FullScreenTriangle.hlsl",
          .function = "FullScreenTriangleVS",
          .type = graphics::ShaderType::vertex}},
    {.id = EngineShader::Id::post_process_ps,
     .info = {.file_name = "PostProcess.hlsl", .function = "PostProcessPS", .type = graphics::ShaderType::pixel}},
    {.id = EngineShader::Id::grid_frustums_cs,
     .info =
         {.file_name = "GridFrustums.hlsl",
          .function = "ComputeGridFrustumsCS",
          .type = graphics::ShaderType::compute}},
    {.id = EngineShader::Id::light_culling_cs,
     .info = {.file_name = "CullLights.hlsl", .function = "CullLightsCS", .type = graphics::ShaderType::compute}},
};

static_assert(_countof(engine_shader_files) == std::to_underlying(EngineShader::Id::count));

struct DxcCompiledShader
{
    ComPtr<IDxcBlob> byte_code;
    ComPtr<IDxcBlobUtf8> errors;
    ComPtr<IDxcBlobUtf8> assembly;
    DxcShaderHash hash;
};

auto to_wstring(const char *const c) -> std::wstring
{
    const std::string s{c};
    return {s.begin(), s.end()};
}

class ShaderCompiler
{
  public:
    ShaderCompiler()
    {
        HRESULT hr{S_OK};
        DXCall(hr = ::DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&_compiler)));
        if (FAILED(hr))
        {
            return;
        }
        DXCall(hr = ::DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&_utils)));
        if (FAILED(hr))
        {
            return;
        }
        DXCall(hr = _utils->CreateDefaultIncludeHandler(&_include_handler));
        if (FAILED(hr))
        {
            return;
        }
    }

    DISABLE_COPY_AND_MOVE(ShaderCompiler);

    auto compile(
        u8 *const data,
        const u32 data_size,
        const graphics::ShaderType::Type type,
        const char *const function,
        const utl::vector<std::wstring> &extra_args) -> DxcCompiledShader
    {
        assert(_compiler && _utils && _include_handler);
        assert(data && data_size && function);
        assert(type < graphics::ShaderType::count);
        HRESULT hr{S_OK};

        ComPtr<IDxcBlobEncoding> source_blob{nullptr};
        DXCall(hr = _utils->CreateBlob(data, data_size, 0, &source_blob));
        if (FAILED(hr))
        {
            return {};
        }
        assert(source_blob && source_blob->GetBufferSize());

        const ShaderFileInfo info{
            .file_name = nullptr,
            .function = function,
            .type = type,
        };

        log::info(log::Category::tools, "Compiling {}", function);

        return compile(source_blob.Get(), get_args(info, extra_args));
    }

    auto compile(
        const ShaderFileInfo info,
        const std::filesystem::path full_path,
        const utl::vector<std::wstring> &extra_args) -> DxcCompiledShader
    {
        assert(_compiler && _utils && _include_handler);
        HRESULT hr{S_OK};

        // Load the source file using Utils interface.
        ComPtr<IDxcBlobEncoding> source_blob{nullptr};
        DXCall(hr = _utils->LoadFile(full_path.c_str(), nullptr, &source_blob));
        if (FAILED(hr))
        {
            return {};
        }
        assert(source_blob && source_blob->GetBufferSize());

        log::info(log::Category::tools, "Compiling {} : {}", info.file_name, info.function);

        return compile(source_blob.Get(), get_args(info, extra_args));
    }

    auto compile(IDxcBlobEncoding *const source_blob, const utl::vector<std::wstring> &compiler_args)
        -> DxcCompiledShader
    {
        DxcBuffer buffer{};
        buffer.Encoding = DXC_CP_ACP; // auto-detect text format, I guess?
        buffer.Ptr = source_blob->GetBufferPointer();
        buffer.Size = source_blob->GetBufferSize();

        utl::vector<LPCWSTR> args;
        for (const auto &arg : compiler_args)
        {
            args.emplace_back(arg.c_str());
        }

        HRESULT hr{S_OK};
        ComPtr<IDxcResult> results{nullptr};
        DXCall(
            hr = _compiler->Compile(
                &buffer, args.data(), static_cast<u32>(args.size()), _include_handler.Get(), IID_PPV_ARGS(&results)));
        if (FAILED(hr))
        {
            return {};
        }

        ComPtr<IDxcBlobUtf8> errors{nullptr};
        DXCall(hr = results->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr));
        if (FAILED(hr))
        {
            return {};
        }

        HRESULT status{S_OK};
        DXCall(hr = results->GetStatus(&status));
        const bool failed{FAILED(hr) || FAILED(status)};

        // The compiler's output: errors when the compilation failed, otherwise warnings.
        if (errors && errors->GetStringLength())
        {
            log_compiler_output({errors->GetStringPointer(), errors->GetStringLength()}, failed);
        }
        if (failed)
        {
            return {};
        }

        ComPtr<IDxcBlob> hash{nullptr};
        DXCall(hr = results->GetOutput(DXC_OUT_SHADER_HASH, IID_PPV_ARGS(&hash), nullptr));
        if (FAILED(hr))
        {
            return {};
        }
        const DxcShaderHash *const hash_buffer{static_cast<const DxcShaderHash *>(hash->GetBufferPointer())};
        // different source code could result in the same byte code, so we only care about byte code hash.
        assert(!(hash_buffer->Flags & DXC_HASHFLAG_INCLUDES_SOURCE));
        for (u32 i{0}; i < _countof(hash_buffer->HashDigest); ++i)
        {
            char hash_bytes[3]{}; // 2 chars for hex value plus termination 0.
            ::sprintf_s(hash_bytes, "%02x", static_cast<u32>(hash_buffer->HashDigest[i]));
            log::debug(log::Category::tools, "Shader hash: {}", hash_bytes);
        }

        ComPtr<IDxcBlob> shader{nullptr};
        DXCall(hr = results->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&shader), nullptr));
        if (FAILED(hr))
        {
            return {};
        }
        buffer.Ptr = shader->GetBufferPointer();
        buffer.Size = shader->GetBufferSize();

        ComPtr<IDxcResult> disasm_results{nullptr};
        DXCall(hr = _compiler->Disassemble(&buffer, IID_PPV_ARGS(&disasm_results)));

        ComPtr<IDxcBlobUtf8> disassembly{nullptr};
        DXCall(hr = disasm_results->GetOutput(DXC_OUT_DISASSEMBLY, IID_PPV_ARGS(&disassembly), nullptr));

        DxcCompiledShader result{};
        result.byte_code.Attach(shader.Detach());
        result.errors.Attach(errors.Detach());
        result.assembly.Attach(disassembly.Detach());
        std::memcpy(&result.hash.HashDigest[0], &hash_buffer->HashDigest[0], _countof(hash_buffer->HashDigest));

        return result;
    }

  private:
    auto get_args(const ShaderFileInfo &info, const utl::vector<std::wstring> &extra_args) -> utl::vector<std::wstring>
    {
        utl::vector<std::wstring> args{};
        if (info.file_name)
        {
            args.emplace_back(to_wstring(info.file_name));
        }

        args.emplace_back(L"-E");
        args.emplace_back(to_wstring(info.function)); // Entry function
        args.emplace_back(L"-T");
        args.emplace_back(to_wstring(_profile_strings[std::to_underlying(info.type)])); // Target profile
        args.emplace_back(L"-I");
        args.emplace_back(to_wstring(shaders_source_path)); // Include path
        args.emplace_back(L"-enable-16bit-types");
        args.emplace_back(DXC_ARG_ALL_RESOURCES_BOUND);
#if _DEBUG
        args.emplace_back(DXC_ARG_DEBUG);
        args.emplace_back(DXC_ARG_SKIP_OPTIMIZATIONS);
#else
        args.emplace_back(DXC_ARG_OPTIMIZATION_LEVEL3);
#endif
        args.emplace_back(DXC_ARG_WARNINGS_ARE_ERRORS);
        args.emplace_back(L"-Qstrip_reflect"); // Strip reflections into a separate blob
        args.emplace_back(L"-Qstrip_debug");   // Strip debug information into a separate blob

        for (const auto &arg : extra_args)
        {
            args.emplace_back(arg.c_str());
        }

        return args;
    }

    // NOTE: Shader Model 6.x can also be used (AS and MS are only supported from SM6.5 on).
    constexpr static const char
        *_profile_strings[]{"vs_6_6", "hs_6_6", "ds_6_6", "gs_6_6", "ps_6_6", "cs_6_6", "as_6_6", "ms_6_6"};
    static_assert(_countof(_profile_strings) == graphics::ShaderType::count);

    ComPtr<IDxcCompiler3> _compiler{nullptr};
    ComPtr<IDxcUtils> _utils{nullptr};
    ComPtr<IDxcIncludeHandler> _include_handler{nullptr};
};

// Get the path to the compiled shaders binary file.
auto get_engine_shaders_path() -> std::filesystem::path
{
    return std::filesystem::path{graphics::get_engine_shaders_path(graphics::GraphicsPlatform::direct3d12)};
}

auto compiled_shaders_are_up_to_date() -> bool
{
    const auto engine_shaders_path{get_engine_shaders_path()};
    if (!std::filesystem::exists(engine_shaders_path))
    {
        return false;
    }
    const auto shaders_compilation_time{std::filesystem::last_write_time(engine_shaders_path)};

    for (const auto &entry : std::filesystem::directory_iterator{shaders_source_path})
    {
        if (entry.last_write_time() > shaders_compilation_time)
        {
            return false;
        }
    }

    return true;
}

auto save_compiled_shaders(const utl::vector<DxcCompiledShader> &shaders) -> bool
{
    const auto engine_shaders_path{get_engine_shaders_path()};
    std::filesystem::create_directories(engine_shaders_path.parent_path());
    std::ofstream file{engine_shaders_path, std::ios::out | std::ios::binary};
    if (!file || !std::filesystem::exists(engine_shaders_path))
    {
        file.close();
        return false;
    }

    for (const auto &shader : shaders)
    {
        void *const byte_code{shader.byte_code->GetBufferPointer()};
        const u64 byte_code_length{shader.byte_code->GetBufferSize()};
        file.write(reinterpret_cast<const char *>(&byte_code_length), sizeof(byte_code_length));
        file.write(reinterpret_cast<const char *>(&shader.hash.HashDigest[0]), _countof(shader.hash.HashDigest));
        file.write(static_cast<const char *>(byte_code), byte_code_length);
    }

    file.close();
    return true;
}

auto pack_compiled_shader(const DxcCompiledShader compiled_shader, const bool include_errors_and_disassembly)
    -> std::unique_ptr<u8[]>
{
    if (compiled_shader.byte_code && compiled_shader.byte_code->GetBufferPointer() &&
        compiled_shader.byte_code->GetBufferSize())
    {
        static_assert(content::CompiledShader::hash_length == _countof(DxcShaderHash::HashDigest));
        const u64 extra_size{
            include_errors_and_disassembly ? sizeof(u64) + sizeof(u64) + compiled_shader.errors->GetStringLength() +
                                                 compiled_shader.assembly->GetStringLength()
                                           : 0};
        const u64 buffer_size{
            sizeof(u64) + content::CompiledShader::hash_length + compiled_shader.byte_code->GetBufferSize() +
            extra_size};
        std::unique_ptr<u8[]> buffer{std::make_unique<u8[]>(buffer_size)};
        utl::BlobStreamWriter blob{buffer.get(), buffer_size};
        blob.write(compiled_shader.byte_code->GetBufferSize());
        blob.write(compiled_shader.hash.HashDigest, content::CompiledShader::hash_length);
        blob.write(
            static_cast<const u8 *>(compiled_shader.byte_code->GetBufferPointer()),
            compiled_shader.byte_code->GetBufferSize());
        if (include_errors_and_disassembly)
        {
            blob.write(compiled_shader.errors->GetStringLength());
            blob.write(compiled_shader.assembly->GetStringLength());
            blob.write(compiled_shader.errors->GetStringPointer(), compiled_shader.errors->GetStringLength());
            blob.write(compiled_shader.assembly->GetStringPointer(), compiled_shader.assembly->GetStringLength());
        }

        assert(blob.offset() == buffer_size);
        return buffer;
    }

    return {};
}

}

auto compile_shader(
    const ShaderFileInfo info,
    u8 *const code,
    const u32 code_size,
    const utl::vector<std::wstring> &extra_args,
    const bool include_errors_and_disassembly /*=false*/) -> std::unique_ptr<u8[]>
{
    assert(!info.file_name && info.function && code && code_size);

    // NOTE: according to marcelolr (https://github.com/Microsoft/DirectXShaderCompiler/issues/79)
    //       "creating compiler instances is pretty cheap, so it's probably not worth the hassle of caching / sharing
    //       them."
    return pack_compiled_shader(
        ShaderCompiler{}.compile(code, code_size, info.type, info.function, extra_args),
        include_errors_and_disassembly);
}

auto compile_shader(
    const ShaderFileInfo info,
    const char *const file_path,
    const utl::vector<std::wstring> &extra_args,
    const bool include_errors_and_disassembly /*=false*/) -> std::unique_ptr<u8[]>
{
    std::filesystem::path full_path{file_path};
    full_path += info.file_name;
    if (!std::filesystem::exists(full_path))
    {
        return {};
    }

    // NOTE: according to marcelolr (https://github.com/Microsoft/DirectXShaderCompiler/issues/79)
    //       "creating compiler instances is pretty cheap, so it's probably not worth the hassle of caching / sharing
    //       them."
    return pack_compiled_shader(ShaderCompiler{}.compile(info, full_path, extra_args), include_errors_and_disassembly);
}

auto compile_shaders() -> bool
{
    if (compiled_shaders_are_up_to_date())
    {
        return true;
    }

    ShaderCompiler compiler{};
    utl::vector<DxcCompiledShader> shaders;
    std::filesystem::path full_path{};

    for (u32 i{0}; i < std::to_underlying(EngineShader::Id::count); ++i)
    {
        const auto &file{engine_shader_files[i]};

        full_path = shaders_source_path;
        full_path += file.info.file_name;
        if (!std::filesystem::exists(full_path))
        {
            return false;
        }
        utl::vector<std::wstring> extra_args{};

        if (file.id == EngineShader::Id::grid_frustums_cs || file.id == EngineShader::Id::light_culling_cs)
        {
            // TODO: get TILE_SIZE value from d3d12::delight
            extra_args.emplace_back(L"-D");
            extra_args.emplace_back(L"TILE_SIZE=32");
        }

        DxcCompiledShader compiled_shader{compiler.compile(file.info, full_path, extra_args)};
        if (compiled_shader.byte_code && compiled_shader.byte_code->GetBufferPointer() &&
            compiled_shader.byte_code->GetBufferSize())
        {
            shaders.emplace_back(std::move(compiled_shader));
        }
        else
        {
            return false;
        }
    }

    return save_compiled_shaders(shaders);
}
