// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"
#include "Graphics/Renderer.h"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

struct ShaderManifestGroup
{
    struct Variant
    {
        u32 key;
        std::vector<std::string> defines;
    };

    std::string name;
    std::filesystem::path file;
    std::string function;
    primal::graphics::ShaderType::Type type;
    std::vector<Variant> variants;
};

enum class ManifestError : u8
{
    unreadable,
    invalid,
};

[[nodiscard]] auto parse_shader_manifest(std::string_view text, const std::filesystem::path &manifest_path)
    -> std::expected<std::vector<ShaderManifestGroup>, ManifestError>;
[[nodiscard]] auto read_shader_manifest(const std::filesystem::path &manifest)
    -> std::expected<std::vector<ShaderManifestGroup>, ManifestError>;
