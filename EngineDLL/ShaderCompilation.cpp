// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from Arash Khatami's original shader compiler implementation.
#include "ShaderCompilation.h"

#include "Content/ContentToEngine.h"
#include "Content/EngineShaderBlob.h"
#include "Core/Log.h"
#include "Graphics/Renderer.h"
#include "Graphics/Shaders/EngineShaders.h"
#include "Graphics/Shaders/ShaderBindings.h"

#if PRIMAL_PLATFORM_WINDOWS
#include <d3d12shader.h>
#include <dxcapi.h>
#include <wrl.h>
#else
#include <dxc/dxcapi.h>
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

import primal.shader_pack;

using namespace primal;
namespace shader_pack = primal::content::shader_pack;
#if PRIMAL_PLATFORM_WINDOWS
using namespace Microsoft::WRL;
#endif

namespace
{

#if PRIMAL_PLATFORM_WINDOWS
template <typename T>
using ComPointer = Microsoft::WRL::ComPtr<T>;
#else
template <typename T>
class ComPointer : public CComPtr<T>
{
  public:
    auto Get() const -> T *
    {
        return this->p;
    }
};
#endif

[[nodiscard]] auto succeeded(const HRESULT result, const std::string_view what) -> bool
{
    if (SUCCEEDED(result))
    {
        return true;
    }
    log::error(log::Category::tools, "{} failed (HRESULT 0x{:08x})", what, static_cast<u32>(result));
    return false;
}

// Logs the compiler's output (errors and warnings) line by line: a build system reads them as they are.
auto log_compiler_output(std::string_view output, const bool failed) -> void
{
    while (!output.empty())
    {
        const std::size_t line_end{output.find('\n')};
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

constexpr const char *shaders_source_path{"../../Engine/Graphics/Shaders/"};
constexpr u32 compiled_shaders_key_version{1};
constexpr u32 shader_pack_key_version{1};

struct DxcCompiledShader
{
    ComPointer<IDxcBlob> byte_code;
    ComPointer<IDxcBlobUtf8> errors;
    ComPointer<IDxcBlobUtf8> assembly;
#if PRIMAL_PLATFORM_WINDOWS
    ComPointer<IDxcBlob> pdb;
    ComPointer<IDxcBlobWide> pdb_name;
#endif
    std::array<u8, content::CompiledShader::hash_length> hash{};
};

auto to_wstring(const std::string_view text) -> std::wstring
{
    std::wstring result;
    result.reserve(text.size());
    for (const unsigned char character : text)
    {
        result += static_cast<wchar_t>(character);
    }
    return result;
}

class ShaderCompiler
{
  public:
    explicit ShaderCompiler(const graphics::GraphicsPlatform platform)
        : _platform{platform}
    {
        if (!succeeded(::DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&_compiler)), "DxcCreateInstance(compiler)"))
        {
            return;
        }
        if (!succeeded(::DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&_utils)), "DxcCreateInstance(utils)"))
        {
            return;
        }
        if (!succeeded(_utils->CreateDefaultIncludeHandler(&_include_handler), "CreateDefaultIncludeHandler"))
        {
            return;
        }
    }

    DISABLE_COPY_AND_MOVE(ShaderCompiler);

    auto is_valid() const -> bool
    {
        return _compiler && _utils && _include_handler;
    }

    auto arguments(const ShaderFileInfo &info, const utl::vector<std::wstring> &extra_args) -> utl::vector<std::wstring>
    {
        return get_args(info, extra_args);
    }

    auto version() const -> std::string
    {
        std::string result;
        ComPointer<IDxcVersionInfo> version_info{};
        if (SUCCEEDED(_compiler->QueryInterface(IID_PPV_ARGS(&version_info))) && version_info)
        {
            u32 major{0};
            u32 minor{0};
            if (SUCCEEDED(version_info->GetVersion(&major, &minor)))
            {
                result = std::to_string(major) + "." + std::to_string(minor);
            }
        }
        ComPointer<IDxcVersionInfo2> version_info2{};
        if (SUCCEEDED(_compiler->QueryInterface(IID_PPV_ARGS(&version_info2))) && version_info2)
        {
            u32 commit_count{0};
            char *commit_hash{nullptr};
            if (SUCCEEDED(version_info2->GetCommitInfo(&commit_count, &commit_hash)) && commit_hash != nullptr)
            {
                result += "." + std::to_string(commit_count) + "+" + commit_hash;
                ::CoTaskMemFree(commit_hash);
            }
        }
        return result;
    }

    auto compile(
        const u8 *const data,
        const u32 data_size,
        const graphics::ShaderType::Type type,
        const char *const function,
        const utl::vector<std::wstring> &extra_args) -> DxcCompiledShader
    {
        assert(data && data_size && function);
        assert(type < graphics::ShaderType::count);

        ComPointer<IDxcBlobEncoding> source_blob{};
        if (!succeeded(_utils->CreateBlob(data, data_size, DXC_CP_UTF8, &source_blob), "IDxcUtils::CreateBlob"))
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
        const std::filesystem::path &full_path,
        const utl::vector<std::wstring> &extra_args) -> DxcCompiledShader
    {
        // Load the source file using Utils interface.
        ComPointer<IDxcBlobEncoding> source_blob{};
        const std::wstring full_path_wide{full_path.wstring()};
        if (!succeeded(_utils->LoadFile(full_path_wide.c_str(), nullptr, &source_blob), "IDxcUtils::LoadFile"))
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
        buffer.Encoding = DXC_CP_UTF8;
        buffer.Ptr = source_blob->GetBufferPointer();
        buffer.Size = source_blob->GetBufferSize();

        utl::vector<LPCWSTR> args;
        for (const auto &arg : compiler_args)
        {
            args.emplace_back(arg.c_str());
        }

        ComPointer<IDxcResult> results{};
        if (!succeeded(
                _compiler->Compile(
                    &buffer,
                    args.data(),
                    static_cast<u32>(args.size()),
                    _include_handler.Get(),
                    IID_PPV_ARGS(&results)),
                "IDxcCompiler3::Compile") ||
            !results)
        {
            return {};
        }

        ComPointer<IDxcBlobUtf8> errors{};
        if (!succeeded(results->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr), "IDxcResult::GetOutput"))
        {
            return {};
        }

        HRESULT status{S_OK};
        const bool status_available{succeeded(results->GetStatus(&status), "IDxcResult::GetStatus")};
        const bool failed{!status_available || FAILED(status)};
        if (status_available && FAILED(status))
        {
            static_cast<void>(succeeded(status, "DXC compilation"));
        }

        // The compiler's output: errors when the compilation failed, otherwise warnings.
        if (errors && errors->GetStringLength())
        {
            log_compiler_output({errors->GetStringPointer(), errors->GetStringLength()}, failed);
        }
        if (failed)
        {
            return {};
        }

        ComPointer<IDxcBlob> shader{};
        if (!succeeded(results->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&shader), nullptr), "DXC_OUT_OBJECT") ||
            !shader || !shader->GetBufferPointer() || !shader->GetBufferSize())
        {
            return {};
        }

        DxcCompiledShader result{};
        if (_platform == graphics::GraphicsPlatform::vulkan)
        {
            result.hash = ::hash_byte_code(
                std::span<const u8>{static_cast<const u8 *>(shader->GetBufferPointer()), shader->GetBufferSize()});
        }
        else
        {
            ComPointer<IDxcBlob> hash{};
            if (!succeeded(
                    results->GetOutput(DXC_OUT_SHADER_HASH, IID_PPV_ARGS(&hash), nullptr), "DXC_OUT_SHADER_HASH") ||
                !hash || hash->GetBufferSize() < sizeof(DxcShaderHash))
            {
                return {};
            }
            const auto *const hash_buffer{static_cast<const DxcShaderHash *>(hash->GetBufferPointer())};
            assert((hash_buffer->Flags & DXC_HASHFLAG_INCLUDES_SOURCE) == 0);
            static_assert(sizeof(hash_buffer->HashDigest) == content::CompiledShader::hash_length);
            std::memcpy(result.hash.data(), hash_buffer->HashDigest, result.hash.size());
        }

        std::string hash_text;
        constexpr char hex_digits[]{"0123456789abcdef"};
        for (const u8 byte : result.hash)
        {
            hash_text += hex_digits[byte >> 4];
            hash_text += hex_digits[byte & 0x0f];
        }
        log::debug(log::Category::tools, "Shader hash: {}", hash_text);

        buffer.Ptr = shader->GetBufferPointer();
        buffer.Size = shader->GetBufferSize();

        if (_platform == graphics::GraphicsPlatform::direct3d12)
        {
            ComPointer<IDxcResult> disasm_results{};
            if (SUCCEEDED(_compiler->Disassemble(&buffer, IID_PPV_ARGS(&disasm_results))) && disasm_results)
            {
                ComPointer<IDxcBlobUtf8> disassembly{};
                if (SUCCEEDED(disasm_results->GetOutput(DXC_OUT_DISASSEMBLY, IID_PPV_ARGS(&disassembly), nullptr)))
                {
                    result.assembly.Attach(disassembly.Detach());
                }
            }
        }
        result.byte_code.Attach(shader.Detach());
        result.errors.Attach(errors.Detach());
#if PRIMAL_PLATFORM_WINDOWS
        if (_platform == graphics::GraphicsPlatform::direct3d12)
        {
            ComPointer<IDxcBlob> pdb{};
            ComPointer<IDxcBlobWide> pdb_name{};
            if (SUCCEEDED(results->GetOutput(DXC_OUT_PDB, IID_PPV_ARGS(&pdb), &pdb_name)))
            {
                result.pdb.Attach(pdb.Detach());
                result.pdb_name.Attach(pdb_name.Detach());
            }
        }
#endif

        return result;
    }

  private:
    auto is_spirv() const -> bool
    {
        return _platform == graphics::GraphicsPlatform::vulkan;
    }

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
        args.emplace_back(engine_shader_source_path().wstring());
        args.emplace_back(L"-enable-16bit-types");
        args.emplace_back(L"-all-resources-bound");
        args.emplace_back(L"-WX");
#ifdef _DEBUG
        args.emplace_back(L"-Zi");
        args.emplace_back(L"-Od");
#else
        args.emplace_back(L"-O3");
#endif
        if (is_spirv())
        {
            args.emplace_back(L"-spirv");
            args.emplace_back(L"-fspv-target-env=vulkan1.3");
            args.emplace_back(L"-fspv-entrypoint-name=main");
            args.emplace_back(L"-fvk-use-dx-layout");
            const auto binding_args{spirv_binding_arguments()};
            for (const std::wstring &arg : binding_args)
            {
                args.emplace_back(arg);
            }
        }
        else
        {
            args.emplace_back(L"-Qstrip_reflect");
            args.emplace_back(L"-Qstrip_debug");
        }

        for (const auto &arg : extra_args)
        {
            args.emplace_back(arg.c_str());
        }

        return args;
    }

    constexpr static std::array<std::string_view, graphics::ShaderType::count>
        _profile_strings{"vs_6_6", "hs_6_6", "ds_6_6", "gs_6_6", "ps_6_6", "cs_6_6", "as_6_6", "ms_6_6"};
    static_assert(_profile_strings.size() == graphics::ShaderType::count);

    graphics::GraphicsPlatform _platform;
    ComPointer<IDxcCompiler3> _compiler{};
    ComPointer<IDxcUtils> _utils{};
    ComPointer<IDxcIncludeHandler> _include_handler{};
};

auto compiled_shaders_key_path(const std::filesystem::path &output) -> std::filesystem::path
{
    std::filesystem::path key_path{output};
    key_path += ".key";
    return key_path;
}

auto key_from_text(const std::string_view text) -> std::string
{
    constexpr u32 hash_length{16};
    constexpr char hex_digits[]{"0123456789abcdef"};
    const auto hash{::hash_byte_code(std::span<const u8>{reinterpret_cast<const u8 *>(text.data()), text.size()})};
    std::string key;
    key.reserve(hash_length * 2);
    for (const u8 byte : hash)
    {
        key += hex_digits[byte >> 4];
        key += hex_digits[byte & 0x0f];
    }
    return key;
}

auto arguments_text(const utl::vector<std::wstring> &args) -> std::string
{
    std::string text;
    bool first{true};
    for (const std::wstring &arg : args)
    {
        if (!first)
        {
            text += ' ';
        }
        for (const wchar_t character : arg)
        {
            text += static_cast<char>(character);
        }
        first = false;
    }
    return text;
}

auto compiled_shaders_key(ShaderCompiler &compiler) -> std::string
{
    std::string text{
        "shaders.bin " + std::to_string(content::engine_shader_blob::current_version) + "." +
        std::to_string(compiled_shaders_key_version) + "\ndxc " + compiler.version() + "\n"};
    for (const graphics::EngineShaderInfo &shader : graphics::engine_shader_table)
    {
        const utl::vector<std::wstring> extra_args{};
        text += shader.file_name;
        text += ' ';
        text += shader.function;
        text += ' ';
        const ShaderFileInfo info{.file_name = shader.file_name, .function = shader.function, .type = shader.type};
        text += arguments_text(compiler.arguments(info, extra_args));
        text += '\n';
    }
    return key_from_text(text);
}

auto compiled_shaders_are_up_to_date(const std::filesystem::path &output, const std::string &key) -> bool
{
    std::error_code ec;
    const std::filesystem::file_time_type output_time{std::filesystem::last_write_time(output, ec)};
    if (ec)
    {
        return false;
    }

    std::ifstream key_file{compiled_shaders_key_path(output)};
    std::string stored_key;
    if (!key_file || !std::getline(key_file, stored_key) || stored_key != key)
    {
        return false;
    }

    std::filesystem::directory_iterator entry{engine_shader_source_path(), ec};
    if (ec)
    {
        return false;
    }
    for (const std::filesystem::directory_iterator end{}; entry != end; entry.increment(ec))
    {
        if (ec || entry->last_write_time(ec) > output_time || ec)
        {
            return false;
        }
    }

    return !ec;
}

auto write_file(const std::filesystem::path &path, const std::span<const u8> bytes) -> bool
{
    if (bytes.size() > static_cast<std::size_t>(
                           (std::numeric_limits<std::streamsize>::max)())) // NOLINT(readability-redundant-parentheses)
    {
        return false;
    }
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec)
        {
            return false;
        }
    }
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    if (!file)
    {
        return false;
    }
    file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(file.flush());
}

auto write_shader_pdb(const DxcCompiledShader &compiled_shader) -> void
{
#if PRIMAL_PLATFORM_WINDOWS && defined(_DEBUG)
    if (!compiled_shader.pdb || !compiled_shader.pdb_name || !compiled_shader.pdb->GetBufferPointer() ||
        !compiled_shader.pdb->GetBufferSize())
    {
        return;
    }
    const std::filesystem::path pdb_name{compiled_shader.pdb_name->GetStringPointer()};
    const std::filesystem::path file_name{pdb_name.filename()};
    if (file_name.empty())
    {
        log::warning(log::Category::tools, "DXC returned an empty PDB name");
        return;
    }
    const std::filesystem::path output{
        std::filesystem::path{graphics::get_engine_shaders_path(graphics::GraphicsPlatform::direct3d12)}.parent_path() /
        "pdb" / file_name};
    const std::span<const u8> bytes{
        static_cast<const u8 *>(compiled_shader.pdb->GetBufferPointer()), compiled_shader.pdb->GetBufferSize()};
    if (!write_file(output, bytes))
    {
        log::warning(log::Category::tools, "Can't write DXC PDB to {}", output.string());
    }
#else
    static_cast<void>(compiled_shader);
#endif
}

auto pack_compiled_shader(const DxcCompiledShader &compiled_shader, const bool include_errors_and_disassembly)
    -> std::unique_ptr<u8[]>
{
    if (compiled_shader.byte_code && compiled_shader.byte_code->GetBufferPointer() &&
        compiled_shader.byte_code->GetBufferSize())
    {
        const u64 errors_size{compiled_shader.errors ? compiled_shader.errors->GetStringLength() : 0};
        const u64 assembly_size{compiled_shader.assembly ? compiled_shader.assembly->GetStringLength() : 0};
        const u64 extra_size{
            include_errors_and_disassembly ? sizeof(u64) + sizeof(u64) + errors_size + assembly_size : 0};
        const u64 buffer_size{
            sizeof(u64) + content::CompiledShader::hash_length + compiled_shader.byte_code->GetBufferSize() +
            extra_size};
        std::unique_ptr<u8[]> buffer{std::make_unique<u8[]>(buffer_size)};
        u8 *position{buffer.get()};
        const u64 byte_code_size{compiled_shader.byte_code->GetBufferSize()};
        std::memcpy(position, &byte_code_size, sizeof(byte_code_size));
        position += sizeof(byte_code_size);
        std::memcpy(position, compiled_shader.hash.data(), compiled_shader.hash.size());
        position += compiled_shader.hash.size();
        std::memcpy(position, compiled_shader.byte_code->GetBufferPointer(), static_cast<std::size_t>(byte_code_size));
        position += byte_code_size;
        if (include_errors_and_disassembly)
        {
            std::memcpy(position, &errors_size, sizeof(errors_size));
            position += sizeof(errors_size);
            std::memcpy(position, &assembly_size, sizeof(assembly_size));
            position += sizeof(assembly_size);
            if (errors_size != 0)
            {
                std::memcpy(
                    position, compiled_shader.errors->GetStringPointer(), static_cast<std::size_t>(errors_size));
                position += errors_size;
            }
            if (assembly_size != 0)
            {
                std::memcpy(
                    position, compiled_shader.assembly->GetStringPointer(), static_cast<std::size_t>(assembly_size));
                position += assembly_size;
            }
        }

        assert(static_cast<u64>(position - buffer.get()) == buffer_size);
        return buffer;
    }

    return {};
}

struct PlatformShaderCompiler
{
    graphics::GraphicsPlatform platform;
    std::unique_ptr<ShaderCompiler> compiler;
};

auto platform_name(const graphics::GraphicsPlatform platform) -> std::string_view
{
    return platform == graphics::GraphicsPlatform::vulkan ? "vulkan" : "d3d12";
}

auto variant_arguments(const ShaderManifestGroup::Variant &variant) -> utl::vector<std::wstring>
{
    utl::vector<std::wstring> arguments;
    for (const std::string &define : variant.defines)
    {
        arguments.emplace_back(L"-D");
        arguments.emplace_back(to_wstring(define));
    }
    return arguments;
}

auto shader_pack_key(
    const std::vector<PlatformShaderCompiler> &compilers,
    const std::span<const ShaderManifestGroup> groups) -> std::string
{
    std::string text{
        "pack " + std::to_string(shader_pack::current_version) + "." + std::to_string(shader_pack_key_version) +
        "\ndxc " + compilers.front().compiler->version() + "\n"};
    for (const PlatformShaderCompiler &platform_compiler : compilers)
    {
        text += platform_name(platform_compiler.platform);
        text += '\n';
        for (const ShaderManifestGroup &group : groups)
        {
            const std::string file_name{group.file.filename().string()};
            const ShaderFileInfo info{
                .file_name = file_name.c_str(), .function = group.function.c_str(), .type = group.type};
            for (const ShaderManifestGroup::Variant &variant : group.variants)
            {
                text += group.name;
                text += ' ';
                text += std::to_string(variant.key);
                text += ' ';
                text += arguments_text(platform_compiler.compiler->arguments(info, variant_arguments(variant)));
                text += '\n';
            }
        }
    }
    return key_from_text(text);
}

auto shader_pack_is_up_to_date(
    const std::filesystem::path &pack,
    const std::string &key,
    const std::span<const std::filesystem::path> dependencies) -> bool
{
    std::error_code ec;
    const std::filesystem::file_time_type pack_time{std::filesystem::last_write_time(pack, ec)};
    if (ec)
    {
        return false;
    }

    std::ifstream key_file{compiled_shaders_key_path(pack)};
    std::string stored_key;
    if (!key_file || !std::getline(key_file, stored_key) || stored_key != key)
    {
        return false;
    }

    for (const std::filesystem::path &dependency : dependencies)
    {
        const std::filesystem::file_time_type dependency_time{std::filesystem::last_write_time(dependency, ec)};
        if (ec || dependency_time > pack_time)
        {
            return false;
        }
    }
    return true;
}

}

auto engine_shader_source_path() -> std::filesystem::path
{
    return std::filesystem::path{shaders_source_path};
}

auto hash_byte_code(const std::span<const u8> bytes) -> std::array<u8, 16>
{
    constexpr u64 fnv_offset_low{0x62b821756295c58d};
    constexpr u64 fnv_offset_high{0x6c62272e07bb0142};
    constexpr u64 fnv_prime_low{0x13b};
    u64 low{fnv_offset_low};
    u64 high{fnv_offset_high};
    for (const u8 byte : bytes)
    {
        low ^= byte;
        const u64 low_lower_product{(low & 0xffff'ffff) * fnv_prime_low};
        const u64 low_upper_product{(low >> 32) * fnv_prime_low};
        const u64 multiplied_low{low_lower_product + (low_upper_product << 32)};
        const u64 carry{(low_upper_product >> 32) + static_cast<u64>(multiplied_low < low_lower_product)};
        high = high * fnv_prime_low + carry + (low << 24);
        low = multiplied_low;
    }

    std::array<u8, 16> hash{};
    for (u32 i{0}; i < sizeof(low); ++i)
    {
        hash[i] = static_cast<u8>(low >> (i * 8));
        hash[i + sizeof(low)] = static_cast<u8>(high >> (i * 8));
    }
    return hash;
}

auto begin_output(const std::filesystem::path &output) -> void
{
    std::error_code ec;
    std::filesystem::remove(compiled_shaders_key_path(output), ec);
    if (ec)
    {
        log::error(log::Category::tools, "Can't remove the stale shader key for {}", output.string());
    }
}

auto finish_output(const std::filesystem::path &output, const std::span<const u8> bytes, const std::string_view key)
    -> std::expected<void, ShaderCompileError>
{
    const std::filesystem::path key_path{compiled_shaders_key_path(output)};
    std::error_code ec;
    std::filesystem::remove(key_path, ec);
    if (ec || !write_file(output, bytes))
    {
        log::error(log::Category::tools, "Can't write compiled shaders to {}", output.string());
        return std::unexpected{ShaderCompileError::write_failed};
    }

    std::ofstream key_file{key_path, std::ios::out | std::ios::trunc};
    if (!key_file)
    {
        log::error(log::Category::tools, "Can't write shader key {}", key_path.string());
        std::filesystem::remove(key_path, ec);
        return std::unexpected{ShaderCompileError::write_failed};
    }
    key_file.write(key.data(), static_cast<std::streamsize>(key.size()));
    key_file.put('\n');
    if (!key_file.flush())
    {
        key_file.close();
        std::filesystem::remove(key_path, ec);
        log::error(log::Category::tools, "Can't write shader key {}", key_path.string());
        return std::unexpected{ShaderCompileError::write_failed};
    }
    return {};
}

auto spirv_binding_arguments() -> utl::vector<std::wstring>
{
    using namespace graphics::shader_bindings;

    utl::vector<std::wstring> args{};
    args.emplace_back(L"-fvk-b-shift");
    args.emplace_back(std::to_wstring(cbv_binding_shift));
    args.emplace_back(std::to_wstring(register_space));
    args.emplace_back(L"-fvk-t-shift");
    args.emplace_back(std::to_wstring(srv_binding_shift));
    args.emplace_back(std::to_wstring(register_space));
    args.emplace_back(L"-fvk-u-shift");
    args.emplace_back(std::to_wstring(uav_binding_shift));
    args.emplace_back(std::to_wstring(register_space));
    args.emplace_back(L"-fvk-s-shift");
    args.emplace_back(std::to_wstring(sampler_binding_shift));
    args.emplace_back(std::to_wstring(register_space));
    args.emplace_back(L"-fvk-bind-resource-heap");
    args.emplace_back(std::to_wstring(resource_heap_binding));
    args.emplace_back(std::to_wstring(resource_heap_set));
    args.emplace_back(L"-fvk-bind-sampler-heap");
    args.emplace_back(std::to_wstring(sampler_heap_binding));
    args.emplace_back(std::to_wstring(sampler_heap_set));
    return args;
}

auto compile_shader(
    const ShaderFileInfo info,
    u8 *const code,
    const u32 code_size,
    const utl::vector<std::wstring> &extra_args,
    const bool include_errors_and_disassembly,
    const graphics::GraphicsPlatform platform) -> std::unique_ptr<u8[]>
{
    assert(!info.file_name && info.function && code && code_size);
    if (platform == graphics::GraphicsPlatform::direct3d12 && !PRIMAL_PLATFORM_WINDOWS)
    {
        log::error(log::Category::tools, "the Linux DXC can't make DXIL");
        return {};
    }
    ShaderCompiler compiler{platform};
    if (!compiler.is_valid())
    {
        return {};
    }
    return pack_compiled_shader(
        compiler.compile(code, code_size, info.type, info.function, extra_args), include_errors_and_disassembly);
}

auto compile_shader(
    const ShaderFileInfo info,
    const char *const file_path,
    const utl::vector<std::wstring> &extra_args,
    const bool include_errors_and_disassembly,
    const graphics::GraphicsPlatform platform) -> std::unique_ptr<u8[]>
{
    if (platform == graphics::GraphicsPlatform::direct3d12 && !PRIMAL_PLATFORM_WINDOWS)
    {
        log::error(log::Category::tools, "the Linux DXC can't make DXIL");
        return {};
    }
    std::filesystem::path full_path{file_path};
    full_path /= info.file_name;
    std::error_code ec;
    if (!std::filesystem::exists(full_path, ec) || ec)
    {
        log::error(log::Category::tools, "Shader source not found: {}", full_path.string());
        return {};
    }

    ShaderCompiler compiler{platform};
    if (!compiler.is_valid())
    {
        return {};
    }
    return pack_compiled_shader(compiler.compile(info, full_path, extra_args), include_errors_and_disassembly);
}

auto compile_shaders(const graphics::GraphicsPlatform platform) -> std::expected<void, ShaderCompileError>
{
    if (platform == graphics::GraphicsPlatform::direct3d12 && !PRIMAL_PLATFORM_WINDOWS)
    {
        log::error(log::Category::tools, "the Linux DXC can't make DXIL");
        return std::unexpected{ShaderCompileError::unsupported_platform};
    }

    ShaderCompiler compiler{platform};
    if (!compiler.is_valid())
    {
        return std::unexpected{ShaderCompileError::dxc_unavailable};
    }

    const std::filesystem::path source_path{engine_shader_source_path()};
    const std::filesystem::path output{graphics::get_engine_shaders_path(platform)};
    std::error_code ec;
    for (const graphics::EngineShaderInfo &shader : graphics::engine_shader_table)
    {
        const std::filesystem::path source{source_path / shader.file_name};
        if (!std::filesystem::exists(source, ec) || ec)
        {
            begin_output(output);
            log::error(log::Category::tools, "Engine shader source not found: {}", source.string());
            return std::unexpected{ShaderCompileError::source_missing};
        }
    }

    const std::string key{compiled_shaders_key(compiler)};
    if (compiled_shaders_are_up_to_date(output, key))
    {
        log::info(
            log::Category::tools,
            "Engine shaders are up to date ({})",
            platform == graphics::GraphicsPlatform::vulkan ? "vulkan" : "d3d12");
        return {};
    }

    begin_output(output);
    const std::filesystem::path key_path{compiled_shaders_key_path(output)};
    if (std::filesystem::exists(key_path, ec) || ec)
    {
        log::error(log::Category::tools, "Can't remove the stale shader key for {}", output.string());
        return std::unexpected{ShaderCompileError::write_failed};
    }

    std::array<std::unique_ptr<u8[]>, std::size(graphics::engine_shader_table)> packed_shaders{};
    std::array<content::compiled_shader_ptr, std::size(graphics::engine_shader_table)> shader_pointers{};
    for (std::size_t i{0}; i < std::size(graphics::engine_shader_table); ++i)
    {
        const graphics::EngineShaderInfo &shader{graphics::engine_shader_table[i]};
        const utl::vector<std::wstring> extra_args{};

        const DxcCompiledShader compiled_shader{compiler.compile(
            ShaderFileInfo{.file_name = shader.file_name, .function = shader.function, .type = shader.type},
            source_path / shader.file_name,
            extra_args)};
        if (!compiled_shader.byte_code || !compiled_shader.byte_code->GetBufferPointer() ||
            compiled_shader.byte_code->GetBufferSize() == 0)
        {
            return std::unexpected{ShaderCompileError::compile_failed};
        }
        write_shader_pdb(compiled_shader);
        packed_shaders[i] = pack_compiled_shader(compiled_shader, false);
        if (!packed_shaders[i])
        {
            return std::unexpected{ShaderCompileError::compile_failed};
        }
        shader_pointers[i] = reinterpret_cast<content::compiled_shader_ptr>(packed_shaders[i].get());
    }

    const std::vector<u8> blob{content::engine_shader_blob::write(shader_pointers)};
    if (blob.empty())
    {
        return std::unexpected{ShaderCompileError::write_failed};
    }
    return finish_output(output, blob, key);
}

auto compile_shader_variants(const ShaderManifestGroup &group, const graphics::GraphicsPlatform platform)
    -> std::expected<std::vector<std::unique_ptr<u8[]>>, ShaderCompileError>
{
    if (platform == graphics::GraphicsPlatform::direct3d12 && !PRIMAL_PLATFORM_WINDOWS)
    {
        return std::unexpected{ShaderCompileError::unsupported_platform};
    }
    if (group.variants.empty() || group.type >= graphics::ShaderType::count)
    {
        return std::unexpected{ShaderCompileError::compile_failed};
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(group.file, ec) || ec)
    {
        log::error(log::Category::tools, "Shader source not found: {}", group.file.string());
        return std::unexpected{ShaderCompileError::source_missing};
    }

    ShaderCompiler compiler{platform};
    if (!compiler.is_valid())
    {
        return std::unexpected{ShaderCompileError::dxc_unavailable};
    }

    std::vector<std::unique_ptr<u8[]>> shaders;
    shaders.reserve(group.variants.size());
    const std::string file_name{group.file.filename().string()};
    const ShaderFileInfo info{.file_name = file_name.c_str(), .function = group.function.c_str(), .type = group.type};
    for (const ShaderManifestGroup::Variant &variant : group.variants)
    {
        const DxcCompiledShader compiled{compiler.compile(info, group.file, variant_arguments(variant))};
        if (!compiled.byte_code || !compiled.byte_code->GetBufferPointer() || !compiled.byte_code->GetBufferSize())
        {
            return std::unexpected{ShaderCompileError::compile_failed};
        }
        write_shader_pdb(compiled);
        std::unique_ptr<u8[]> shader{pack_compiled_shader(compiled, false)};
        if (!shader)
        {
            return std::unexpected{ShaderCompileError::compile_failed};
        }
        shaders.emplace_back(std::move(shader));
    }
    return shaders;
}

auto default_shader_pack_platforms() -> std::span<const graphics::GraphicsPlatform>
{
#if PRIMAL_PLATFORM_WINDOWS
    static constexpr std::array platforms{graphics::GraphicsPlatform::direct3d12, graphics::GraphicsPlatform::vulkan};
#else
    static constexpr std::array platforms{graphics::GraphicsPlatform::vulkan};
#endif
    return platforms;
}

auto shader_pack_dependencies(const std::filesystem::path &manifest, const std::span<const ShaderManifestGroup> groups)
    -> std::vector<std::filesystem::path>
{
    std::vector<std::filesystem::path> dependencies{manifest};
    dependencies.reserve(groups.size() + 16);
    for (const ShaderManifestGroup &group : groups)
    {
        dependencies.emplace_back(group.file);
    }

    std::error_code ec;
    std::filesystem::recursive_directory_iterator entry{engine_shader_source_path(), ec};
    if (!ec)
    {
        for (const std::filesystem::recursive_directory_iterator end{}; entry != end; entry.increment(ec))
        {
            if (ec)
            {
                break;
            }
            if (entry->is_regular_file(ec) && !ec)
            {
                dependencies.emplace_back(entry->path());
            }
        }
    }
    std::ranges::sort(dependencies);
    dependencies.erase(std::ranges::unique(dependencies).begin(), dependencies.end());
    return dependencies;
}

auto compile_shader_pack(
    const std::filesystem::path &manifest,
    const std::filesystem::path &pack,
    const std::span<const graphics::GraphicsPlatform> platforms) -> std::expected<void, ShaderCompileError>
{
    const auto fail = [&](const ShaderCompileError error) -> std::expected<void, ShaderCompileError>
    {
        begin_output(pack);
        return std::unexpected{error};
    };

    const auto groups{read_shader_manifest(manifest)};
    if (!groups)
    {
        return fail(ShaderCompileError::source_missing);
    }
    if (platforms.empty())
    {
        return fail(ShaderCompileError::unsupported_platform);
    }

    std::vector<PlatformShaderCompiler> compilers;
    compilers.reserve(platforms.size());
    for (const graphics::GraphicsPlatform platform : platforms)
    {
        if (platform >= graphics::GraphicsPlatform::count ||
            (platform == graphics::GraphicsPlatform::direct3d12 && !PRIMAL_PLATFORM_WINDOWS) ||
            std::ranges::any_of(
                compilers, [platform](const PlatformShaderCompiler &entry) { return entry.platform == platform; }))
        {
            return fail(ShaderCompileError::unsupported_platform);
        }
        auto compiler{std::make_unique<ShaderCompiler>(platform)};
        if (!compiler->is_valid())
        {
            return fail(ShaderCompileError::dxc_unavailable);
        }
        compilers.emplace_back(PlatformShaderCompiler{.platform = platform, .compiler = std::move(compiler)});
    }

    const std::vector<std::filesystem::path> dependencies{shader_pack_dependencies(manifest, *groups)};
    std::error_code ec;
    for (const std::filesystem::path &dependency : dependencies)
    {
        if (!std::filesystem::is_regular_file(dependency, ec) || ec)
        {
            log::error(log::Category::tools, "Shader pack dependency not found: {}", dependency.string());
            return fail(ShaderCompileError::source_missing);
        }
    }

    const std::string key{shader_pack_key(compilers, *groups)};
    if (shader_pack_is_up_to_date(pack, key, dependencies))
    {
        log::info(log::Category::tools, "Shader pack is up to date: {}", pack.string());
        return {};
    }
    begin_output(pack);

    std::vector<shader_pack::GroupData> pack_groups;
    pack_groups.reserve(groups->size());
    std::vector<std::unique_ptr<u8[]>> shader_storage;
    for (const ShaderManifestGroup &group : *groups)
    {
        shader_pack::GroupData pack_group{
            .name = group.name,
            .type = group.type,
        };
        pack_group.keys.reserve(group.variants.size());
        for (const ShaderManifestGroup::Variant &variant : group.variants)
        {
            pack_group.keys.emplace_back(variant.key);
        }

        const std::string file_name{group.file.filename().string()};
        const ShaderFileInfo info{
            .file_name = file_name.c_str(), .function = group.function.c_str(), .type = group.type};
        for (const PlatformShaderCompiler &platform_compiler : compilers)
        {
            const std::size_t backend{std::to_underlying(platform_compiler.platform)};
            auto &shaders{pack_group.shaders[backend]};
            shaders.reserve(group.variants.size());
            for (const ShaderManifestGroup::Variant &variant : group.variants)
            {
                const DxcCompiledShader compiled{
                    platform_compiler.compiler->compile(info, group.file, variant_arguments(variant))};
                if (!compiled.byte_code || !compiled.byte_code->GetBufferPointer() ||
                    !compiled.byte_code->GetBufferSize())
                {
                    return std::unexpected{ShaderCompileError::compile_failed};
                }
                write_shader_pdb(compiled);
                std::unique_ptr<u8[]> shader{pack_compiled_shader(compiled, false)};
                if (!shader)
                {
                    return std::unexpected{ShaderCompileError::compile_failed};
                }
                const content::compiled_shader_ptr shader_header{
                    reinterpret_cast<content::compiled_shader_ptr>(shader.get())};
                shaders.emplace_back(shader.get(), static_cast<std::size_t>(shader_header->buffer_size()));
                shader_storage.emplace_back(std::move(shader));
            }
        }
        pack_groups.emplace_back(std::move(pack_group));
    }

    const std::vector<u8> bytes{shader_pack::write(pack_groups)};
    if (bytes.empty())
    {
        log::error(log::Category::tools, "Can't write shader pack {}", pack.string());
        return std::unexpected{ShaderCompileError::write_failed};
    }
    return finish_output(pack, bytes, key);
}
