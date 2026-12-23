// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from Arash Khatami's original shader compiler implementation.
#pragma once
#include "Common/PlatformDetection.h"
#include "Common/PrimitiveTypes.h"
#include "Graphics/Renderer.h"
#include "ShaderManifest.h"
#include "Utilities/Vector.h"

#include <array>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct ShaderFileInfo
{
    const char *file_name;
    const char *function;
    primal::graphics::ShaderType::Type type;
};

inline constexpr primal::graphics::GraphicsPlatform default_shader_platform{
#if PRIMAL_PLATFORM_WINDOWS
    primal::graphics::GraphicsPlatform::direct3d12
#else
    primal::graphics::GraphicsPlatform::vulkan
#endif
};

enum class ShaderCompileError : u8
{
    dxc_unavailable,
    source_missing,
    compile_failed,
    write_failed,
    unsupported_platform,
};

auto compile_shader(
    ShaderFileInfo info,
    u8 *code,
    u32 code_size,
    const primal::utl::vector<std::wstring> &extra_args,
    bool include_errors_and_disassembly = false,
    primal::graphics::GraphicsPlatform platform = default_shader_platform) -> std::unique_ptr<u8[]>;
auto compile_shader(
    ShaderFileInfo info,
    const char *file_path,
    const primal::utl::vector<std::wstring> &extra_args,
    bool include_errors_and_disassembly = false,
    primal::graphics::GraphicsPlatform platform = default_shader_platform) -> std::unique_ptr<u8[]>;
[[nodiscard]] auto compile_shaders(primal::graphics::GraphicsPlatform platform = default_shader_platform)
    -> std::expected<void, ShaderCompileError>;
[[nodiscard]] auto compile_shader_variants(
    const ShaderManifestGroup &group,
    primal::graphics::GraphicsPlatform platform)
    -> std::expected<std::vector<std::unique_ptr<u8[]>>, ShaderCompileError>;
[[nodiscard]] auto default_shader_pack_platforms() -> std::span<const primal::graphics::GraphicsPlatform>;
[[nodiscard]] auto compile_shader_pack(
    const std::filesystem::path &manifest,
    const std::filesystem::path &pack,
    std::span<const primal::graphics::GraphicsPlatform> platforms) -> std::expected<void, ShaderCompileError>;
[[nodiscard]] auto shader_pack_dependencies(
    const std::filesystem::path &manifest,
    std::span<const ShaderManifestGroup> groups) -> std::vector<std::filesystem::path>;
[[nodiscard]] auto spirv_binding_arguments() -> primal::utl::vector<std::wstring>;
[[nodiscard]] auto engine_shader_source_path() -> std::filesystem::path;
[[nodiscard]] auto hash_byte_code(std::span<const u8> bytes) -> std::array<u8, 16>;
auto begin_output(const std::filesystem::path &output) -> void;
[[nodiscard]] auto finish_output(const std::filesystem::path &output, std::span<const u8> bytes, std::string_view key)
    -> std::expected<void, ShaderCompileError>;
