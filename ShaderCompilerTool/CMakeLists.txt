# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

find_path(DXC_INCLUDE_DIR NAMES dxc/dxcapi.h REQUIRED)
find_library(DXC_LIBRARY NAMES dxcompiler REQUIRED)

add_library(ShaderCompiler STATIC
        ../ShaderCompiler/ShaderCompilation.cpp
        ../ShaderCompiler/ShaderManifest.cpp
        ../ShaderCompiler/ShaderHotReload.cpp
        Spirv.cpp
        ShaderLayoutCheck.cpp
)
target_include_directories(ShaderCompiler PUBLIC ${PROJECT_SOURCE_DIR}/ShaderCompiler ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(ShaderCompiler SYSTEM PRIVATE ${DXC_INCLUDE_DIR})
target_link_libraries(ShaderCompiler PUBLIC Engine PRIVATE primal::build_settings ${DXC_LIBRARY})

add_executable(ShaderCompilerTool Main.cpp)
target_link_libraries(ShaderCompilerTool PRIVATE ShaderCompiler Engine)
set_target_properties(ShaderCompilerTool PROPERTIES
        OUTPUT_NAME PrimalShaderCompiler
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)

add_custom_target(EngineShaders ALL
        COMMAND ShaderCompilerTool vulkan
        COMMAND ShaderCompilerTool --pack ../../EngineTest/TestShader.shaders shaders/TestShader.shaderpack
        COMMAND ShaderCompilerTool --pack ../../Editor/Shaders/EditorDefault.shaders shaders/EditorDefault.shaderpack
        COMMAND ShaderCompilerTool --pack ../../ContentTools/ContentTools.shaders shaders/ContentTools.shaderpack vulkan
        COMMENT "Compiling engine shaders (when changed)"
        VERBATIM
)
add_dependencies(EngineShaders ShaderCompilerTool)