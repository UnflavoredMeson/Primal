# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# UnitTests: the automated tests (doctest). One executable runs every test and exits non-zero when one fails.
#   x64/<Config>/UnitTests                      run everything
#   x64/<Config>/UnitTests -ts="utl::vector"    one test suite (--help lists the options)
#   ctest --test-dir build/<preset>             the same through CTest

add_executable(UnitTests
        Main.cpp
        MathTests.cpp
        PlatformTests.cpp
        PlatformTrashTests.cpp
        ProcessTests.cpp
        VulkanLoaderTests.cpp
        VulkanDeviceTests.cpp
        VulkanResourceTests.cpp
        VulkanContentTests.cpp
        IblTests.cpp
        PrimitiveMeshTests.cpp
        FbxImportTests.cpp
        EnginePackingTests.cpp
        TextureImportTests.cpp
        PrimalImportTests.cpp
        ../PrimalImport/Arguments.cpp
        ../PrimalImport/Batch.cpp
        ../PrimalImport/Import.cpp
        FreeListTests.cpp
        ActorMessageTests.cpp
        ActorTests.cpp
        FrameTests.cpp
        JobTests.cpp
        VectorTests.cpp
        IOStreamTests.cpp
        EngineShaderBlobTests.cpp
        ShaderCompilerTests.cpp
        ShaderLayoutTests.cpp
        ShaderSharedTypesTests.cpp
        ShaderManifestTests.cpp
        ShaderPackTests.cpp
        ShaderHotReloadTests.cpp
        IdTests.cpp
        LogTests.cpp
        InputSDLTests.cpp
        DialogTests.cpp
        AssetImportTests.cpp
        EditorAssetTests.cpp
        EditorCopyTests.cpp
        EditorEditTests.cpp
        EditorFileTests.cpp
        EditorImportTests.cpp
        EditorMeshTests.cpp
        EditorModelTests.cpp
        EditorViewTests.cpp
        EditorPanelTests.cpp
        EditorPrefabTests.cpp
    EditorSceneViewTests.cpp
        EditorThemeTests.cpp
        EditorUiTests.cpp
        EditorWidgetTests.cpp
        UiTestEngine.cpp
        SharedStateTests.cpp
        EcsTests.cpp
        HierarchyTests.cpp
        ReflectionTests.cpp
        RenderComponentTests.cpp
        RenderPartTests.cpp
        ActorReflectionTests.cpp
        PrefabTests.cpp
        CameraTests.cpp
        LightSetTests.cpp
        SceneTests.cpp
        GameScriptTests.cpp
        GameLibraryTests.cpp
        TypeRegistryTests.cpp
        TypeRegistryOtherFile.cpp
        ReflectionToolTests.cpp
)
add_dependencies(UnitTests EngineShaders)
add_dependencies(UnitTests PrimalImport)

# doctest is downloaded at configure time (cmake/PrimalDependencies.cmake).
target_link_libraries(UnitTests PRIVATE Engine EditorCore EditorUITest ContentTools ShaderCompiler PrimalReflectTool primal::doctest ${CMAKE_DL_LIBS})
target_include_directories(UnitTests PRIVATE "${PROJECT_SOURCE_DIR}/PrimalImport")
target_compile_definitions(UnitTests PRIVATE
        VK_NO_PROTOTYPES
        PRIMAL_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data"
        PRIMAL_IMPORT_PATH="$<TARGET_FILE:PrimalImport>"
)
primal_reflect(UnitTests PRIVATE GameScriptTests.cpp ActorReflectionTests.cpp PrefabTests.cpp EditorEditTests.cpp)

add_library(EngineStateTestPlugin MODULE EngineStateTestPlugin.cpp)
target_link_libraries(EngineStateTestPlugin PRIVATE Engine)
set_target_properties(EngineStateTestPlugin PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        OUTPUT_NAME PrimalTestEngineState
        LIBRARY_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)
add_dependencies(UnitTests EngineStateTestPlugin)
if (NOT WIN32)
    target_compile_definitions(UnitTests PRIVATE PRIMAL_TEST_PLUGIN_PATH=\"$<TARGET_FILE:EngineStateTestPlugin>\")
endif ()

add_library(TestGameLibrary MODULE GameLibrary/GameLibrary.cpp)
target_link_libraries(TestGameLibrary PRIVATE Engine)
set_target_properties(TestGameLibrary PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        OUTPUT_NAME PrimalTestGameLibrary
        LIBRARY_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)
primal_reflect(TestGameLibrary PRIVATE GameLibrary/GameLibrary.cpp)
add_dependencies(UnitTests TestGameLibrary)
if (NOT WIN32)
    target_compile_definitions(UnitTests PRIVATE PRIMAL_TEST_GAME_LIBRARY=\"$<TARGET_FILE:TestGameLibrary>\")
endif ()

set_target_properties(UnitTests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)

add_test(NAME UnitTests COMMAND UnitTests)