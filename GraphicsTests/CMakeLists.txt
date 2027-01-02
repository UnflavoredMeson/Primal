# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# GraphicsTests: the automated tests that open windows and render (doctest). They need a display and a GPU device;
# a virtual display (Xvfb) with a software device (lavapipe) will do, which is what CI uses. PRIMAL_GRAPHICS picks
# the backend at runtime (vulkan or d3d12); without it the platform's default is used.
#   x64/<Config>/GraphicsTests                           run everything
#   x64/<Config>/GraphicsTests -ts="graphics scene"      one test suite (--help lists the options)
#   ctest --test-dir build/<preset> -L graphics          the same through CTest

add_executable(GraphicsTests
    Main.cpp
    TestSession.cpp
    TestContent.cpp
    WindowTests.cpp
    WindowInputTests.cpp
    SurfaceTests.cpp
    SceneTests.cpp
    UiPassTests.cpp
    OffscreenSurfaceTests.cpp
    EditorSceneTests.cpp
    LightCullingTests.cpp
    PickingTests.cpp
)

# doctest is downloaded at configure time (cmake/PrimalDependencies.cmake). ShaderCompiler: the tests compile the
# engine shaders when they changed. EngineShaders: the engine's shaders and the TestShader pack.
target_link_libraries(GraphicsTests PRIVATE Engine EditorCore EditorUI ShaderCompiler primal::doctest)
target_include_directories(GraphicsTests PRIVATE "${PROJECT_SOURCE_DIR}/UnitTests")
target_compile_definitions(GraphicsTests PRIVATE
    VK_NO_PROTOTYPES
    PRIMAL_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/UnitTests/Data"
)
add_dependencies(GraphicsTests EngineShaders)
set_target_properties(GraphicsTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)

# Labelled, so that "ctest -LE graphics" runs only the tests that need no display and no GPU.
add_test(NAME GraphicsTests COMMAND GraphicsTests)
set_tests_properties(GraphicsTests PROPERTIES LABELS graphics)
