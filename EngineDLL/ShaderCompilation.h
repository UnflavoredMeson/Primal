// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Graphics/Renderer.h"
#include "Utilities/Vector.h"

struct ShaderFileInfo
{
    const char *file_name;
    const char *function;
    primal::graphics::ShaderType::Type type;
};

auto compile_shader(
    ShaderFileInfo info,
    u8 *code,
    u32 code_size,
    const primal::utl::vector<std::wstring> &extra_args,
    bool include_errors_and_disassembly = false) -> std::unique_ptr<u8[]>;
auto compile_shader(
    ShaderFileInfo info,
    const char *file_path,
    const primal::utl::vector<std::wstring> &extra_args,
    bool include_errors_and_disassembly = false) -> std::unique_ptr<u8[]>;
auto compile_shaders() -> bool;
