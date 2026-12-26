// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Graphics/Renderer.h"

#include <iterator>

namespace primal::graphics
{

// A new engine shader needs an id and a row here; this is the only engine-shader list.
struct EngineShader
{
    enum Id : u32
    {
        fullscreen_triangle_vs,
        post_process_ps,
        grid_frustums_cs,
        light_culling_cs,
        ui_pass_vs,
        ui_pass_ps,
        entity_id_vs,
        entity_id_ps,
        outline_ps,

        count
    };
};

struct EngineShaderInfo
{
    EngineShader::Id id;
    const char *file_name;
    const char *function;
    ShaderType::Type type;
};

inline constexpr EngineShaderInfo engine_shader_table[] = {
    {.id = EngineShader::fullscreen_triangle_vs,
     .file_name = "FullScreenTriangle.hlsl",
     .function = "FullScreenTriangleVS",
     .type = ShaderType::vertex},
    {.id = EngineShader::post_process_ps,
     .file_name = "PostProcess.hlsl",
     .function = "PostProcessPS",
     .type = ShaderType::pixel},
    {.id = EngineShader::grid_frustums_cs,
     .file_name = "GridFrustums.hlsl",
     .function = "ComputeGridFrustumsCS",
     .type = ShaderType::compute},
    {.id = EngineShader::light_culling_cs,
     .file_name = "CullLights.hlsl",
     .function = "CullLightsCS",
     .type = ShaderType::compute},
    {.id = EngineShader::ui_pass_vs, .file_name = "UiPass.hlsl", .function = "UiPassVS", .type = ShaderType::vertex},
    {.id = EngineShader::ui_pass_ps, .file_name = "UiPass.hlsl", .function = "UiPassPS", .type = ShaderType::pixel},
    {.id = EngineShader::entity_id_vs,
     .file_name = "EntityId.hlsl",
     .function = "EntityIdVS",
     .type = ShaderType::vertex},
    {.id = EngineShader::entity_id_ps,
     .file_name = "EntityId.hlsl",
     .function = "EntityIdPS",
     .type = ShaderType::pixel},
    {.id = EngineShader::outline_ps, .file_name = "Outline.hlsl", .function = "OutlinePS", .type = ShaderType::pixel},
};

static_assert(std::size(engine_shader_table) == EngineShader::count);
static_assert(
    []
    {
        for (u32 i{0}; i < std::size(engine_shader_table); ++i)
        {
            if (engine_shader_table[i].id != i)
            {
                return false;
            }
        }
        return true;
    }());

}
