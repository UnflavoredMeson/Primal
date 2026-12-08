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
        FreeListTests.cpp
        FrameTests.cpp
        JobTests.cpp
        VectorTests.cpp
        IOStreamTests.cpp
        IdTests.cpp
        LogTests.cpp
        InputSDLTests.cpp
        SharedStateTests.cpp
        EcsTests.cpp
        HierarchyTests.cpp
        ReflectionTests.cpp
        RenderComponentTests.cpp
        TypeRegistryTests.cpp
        TypeRegistryOtherFile.cpp
        ReflectionToolTests.cpp
)

# doctest is downloaded at configure time (cmake/PrimalDependencies.cmake).
target_link_libraries(UnitTests PRIVATE Engine PrimalReflectTool primal::doctest ${CMAKE_DL_LIBS})
target_compile_definitions(UnitTests PRIVATE PRIMAL_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data")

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

set_target_properties(UnitTests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)

add_test(NAME UnitTests COMMAND UnitTests)