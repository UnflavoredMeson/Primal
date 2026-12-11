# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

set(_primal_tests ENTITY_COMPONENTS WINDOW RENDERER)
if (NOT PRIMAL_ENGINE_TEST IN_LIST _primal_tests)
    message(FATAL_ERROR "PRIMAL_ENGINE_TEST must be one of: ${_primal_tests} (got '${PRIMAL_ENGINE_TEST}')")
endif ()
# The renderer test needs the D3D12 graphics backend, which is not available in the Linux build.
if (PRIMAL_ENGINE_TEST STREQUAL "RENDERER")
    message(FATAL_ERROR "PRIMAL_ENGINE_TEST=RENDERER needs the D3D12 graphics backend, which is only available on Windows")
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

foreach (_test IN LISTS _primal_tests)
    if (_test STREQUAL PRIMAL_ENGINE_TEST)
        target_compile_definitions(EngineTest PRIVATE TEST_${_test}=1)
    else ()
        target_compile_definitions(EngineTest PRIVATE TEST_${_test}=0)
    endif ()
endforeach ()

target_link_libraries(EngineTest PRIVATE Engine)

# EngineTest goes to x64/<Config>/ (set in the root CMakeLists.txt), like the Windows build, so the relative
# paths used by the tests (../../x64/<assets>, ../../Engine/Graphics/...) resolve the same way.
