# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

set(_primal_tests ENTITY_COMPONENTS WINDOW RENDERER SURFACES EDITOR_UI)
if (NOT PRIMAL_ENGINE_TEST IN_LIST _primal_tests)
    message(FATAL_ERROR "PRIMAL_ENGINE_TEST must be one of: ${_primal_tests} (got '${PRIMAL_ENGINE_TEST}')")
endif ()

add_executable(EngineTest Main.cpp)

# The entity stress test has its own frame-driven implementation.
if (PRIMAL_ENGINE_TEST STREQUAL "ENTITY_COMPONENTS")
    target_sources(EngineTest PRIVATE TestEntityComponents.cpp)
endif ()

# Lights.cpp and Scripts.cpp are only used by the renderer test
if (PRIMAL_ENGINE_TEST STREQUAL "RENDERER")
    target_sources(EngineTest PRIVATE
            TestRenderer.cpp
            RenderItem.cpp
            Lights.cpp
            Scripts.cpp
    )
    primal_reflect(EngineTest PRIVATE Scripts.cpp)
    target_link_libraries(EngineTest PRIVATE ShaderCompiler)
endif ()

# The surfaces test clears the screen on the Vulkan backend.
if (PRIMAL_ENGINE_TEST STREQUAL "SURFACES")
    target_sources(EngineTest PRIVATE TestSurfaces.cpp)
endif ()

# The editor UI test draws Dear ImGui's demo through the renderer's UI pass.
if (PRIMAL_ENGINE_TEST STREQUAL "EDITOR_UI")
    target_sources(EngineTest PRIVATE TestEditorUi.cpp TestEditorUiPlatform.cpp TestEditorUiWidgets.cpp)
    target_link_libraries(EngineTest PRIVATE EditorUI ShaderCompiler)
    add_dependencies(EngineTest EngineShaders)
endif ()

foreach (_test IN LISTS _primal_tests)
    if (_test STREQUAL PRIMAL_ENGINE_TEST)
        target_compile_definitions(EngineTest PRIVATE TEST_${_test}=1)
    else ()
        target_compile_definitions(EngineTest PRIVATE TEST_${_test}=0)
    endif ()
endforeach ()

target_link_libraries(EngineTest PRIVATE Engine)

# EngineTest goes to x64/<Config>/ (set in the root CMakeLists.txt), like the Windows build. Assets live beside the
# executable; paths into the source tree (../../Engine/Graphics/...) resolve the same way as on Windows.

# The surfaces test (the Vulkan backend). The test mode is a build setting, so it has its own build folder. The
# target builds it and runs it: four windows clear with a pulsing color. Esc quits.
# NOTE: the EngineTest goes to the shared x64/<Config>/ output folder, so the last Debug build wins.
add_custom_target(EngineTestSurfaces
        COMMAND "${CMAKE_COMMAND}" --preset linux-debug-surfaces -S "${PROJECT_SOURCE_DIR}"
        COMMAND "${CMAKE_COMMAND}" --build "${PROJECT_SOURCE_DIR}/build/linux-debug-surfaces" --target EngineTest
        COMMAND "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>/EngineTest"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
        USES_TERMINAL
        COMMENT "Running the surfaces test (the Vulkan backend)"
        VERBATIM
)

set(PrimalTestAssetSources "$ENV{PRIMAL_TEST_ASSET_SOURCES}" CACHE PATH "Local source assets for EngineTest")
if (PrimalTestAssetSources)
    add_custom_target(EngineTestAssets
            COMMAND "$<TARGET_FILE:PrimalImport>" --batch "${CMAKE_CURRENT_SOURCE_DIR}/TestAssets.import"
                    "${PrimalTestAssetSources}" assets
            WORKING_DIRECTORY "$<TARGET_FILE_DIR:EngineTest>"
            VERBATIM
    )
    add_dependencies(EngineTestAssets PrimalImport)
else ()
    add_custom_target(EngineTestAssets
            COMMAND "${CMAKE_COMMAND}"
                    -G "${CMAKE_GENERATOR}"
                    "-DFETCHCONTENT_BASE_DIR=${CMAKE_BINARY_DIR}/_deps"
                    "-DPRIMAL_TEST_ASSET_OUTPUT_DIR=$<TARGET_FILE_DIR:EngineTest>/assets"
                    -S "${CMAKE_CURRENT_SOURCE_DIR}/FetchTestAssets"
                    -B "${CMAKE_BINARY_DIR}/EngineTestAssetFetch"
            VERBATIM
    )
endif ()
