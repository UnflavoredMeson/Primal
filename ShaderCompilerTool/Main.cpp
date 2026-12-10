// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Core/Log.h"
#include "Platform/Platform.h"
#include "ShaderCompilation.h"
#include "ShaderLayoutCheck.h"

#include <optional>
#include <string_view>
#include <vector>

namespace
{

auto parse_platform(const std::string_view name) -> std::optional<primal::graphics::GraphicsPlatform>
{
    if (name == "d3d12")
    {
        return primal::graphics::GraphicsPlatform::direct3d12;
    }
    if (name == "vulkan")
    {
        return primal::graphics::GraphicsPlatform::vulkan;
    }
    return std::nullopt;
}

auto platform_name(const primal::graphics::GraphicsPlatform platform) -> std::string_view
{
    return platform == primal::graphics::GraphicsPlatform::vulkan ? "vulkan" : "d3d12";
}

auto run(const int argc, char **argv) -> int
{
    if (argc > 1 && std::string_view{argv[1]} == "--pack")
    {
        if (argc < 4)
        {
            primal::log::error(
                primal::log::Category::tools, "Usage: PrimalShaderCompiler --pack <manifest> <pack> [d3d12] [vulkan]");
            return 2;
        }

        std::vector<primal::graphics::GraphicsPlatform> pack_platforms;
        if (argc == 4)
        {
            const auto defaults{default_shader_pack_platforms()};
            pack_platforms.assign(defaults.begin(), defaults.end());
        }
        else
        {
            for (int i{4}; i < argc; ++i)
            {
                const auto platform{parse_platform(argv[i])};
                if (!platform)
                {
                    primal::log::error(primal::log::Category::tools, "Unknown backend: {}", argv[i]);
                    return 2;
                }
                pack_platforms.emplace_back(*platform);
            }
        }

        if (!primal::shader_compiler::check_shared_type_layouts())
        {
            primal::log::error(
                primal::log::Category::tools, "PrimalShaderCompiler: error: shared shader layouts do not match");
            return 1;
        }
        if (!compile_shader_pack(argv[2], argv[3], pack_platforms))
        {
            primal::log::error(
                primal::log::Category::tools, "PrimalShaderCompiler: error: failed to compile shader pack");
            return 1;
        }
        return 0;
    }

    std::vector<primal::graphics::GraphicsPlatform> platforms;
    if (argc == 1)
    {
        platforms.emplace_back(default_shader_platform);
    }
    else
    {
        for (int i{1}; i < argc; ++i)
        {
            const auto platform{parse_platform(argv[i])};
            if (!platform)
            {
                primal::log::error(primal::log::Category::tools, "Unknown backend: {}", argv[i]);
                primal::log::error(
                    primal::log::Category::tools,
                    "Usage: PrimalShaderCompiler [d3d12] [vulkan] | --pack <manifest> <pack> [d3d12] [vulkan]");
                return 2;
            }
            platforms.emplace_back(*platform);
        }
    }

    for (const primal::graphics::GraphicsPlatform platform : platforms)
    {
        if (!compile_shaders(platform))
        {
            primal::log::error(
                primal::log::Category::tools,
                "PrimalShaderCompiler: error: failed to compile the engine shaders for {}",
                platform_name(platform));
            return 1;
        }
    }
    if (!primal::shader_compiler::check_shared_type_layouts())
    {
        primal::log::error(
            primal::log::Category::tools, "PrimalShaderCompiler: error: shared shader layouts do not match");
        return 1;
    }
    return 0;
}

}

auto main(const int argc, char **argv) -> int
{
    primal::log::set_console_style(primal::log::ConsoleStyle::plain);
    primal::log::initialize();
    if (!primal::platform::set_current_directory_to_executable_path())
    {
        primal::log::error(primal::log::Category::tools, "Failed to set the current directory to the executable path");
        primal::log::shutdown();
        return 1;
    }
    const int result{run(argc, argv)};
    primal::log::shutdown();
    return result;
}
