// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Graphics/Shaders/EngineShaders.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "Platform/Platform.h"
#include "ShaderCompilation.h"

#include <doctest.h>

#include <filesystem>

using namespace primal;

TEST_SUITE_BEGIN("shader shared types");

TEST_CASE("the shared constants reach C++")
{
    CHECK(graphics::hlsl::LightCullingTileSize == 32);
    CHECK(graphics::hlsl::MaxAverageLightsPerTile == 256);
    CHECK(graphics::hlsl::LIGHT_TYPE_DIRECTIONAL_LIGHT == 0);
    CHECK(graphics::hlsl::LIGHT_TYPE_POINT_LIGHT == 1);
    CHECK(graphics::hlsl::LIGHT_TYPE_SPOTLIGHT == 2);
}

TEST_CASE("the engine shader table names existing files")
{
    REQUIRE(platform::set_current_directory_to_executable_path());

    for (const graphics::EngineShaderInfo &shader : graphics::engine_shader_table)
    {
        CHECK(std::filesystem::exists(engine_shader_source_path() / shader.file_name));
    }
}

TEST_SUITE_END();
