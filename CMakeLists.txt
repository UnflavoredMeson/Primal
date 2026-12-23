# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# CMake build for Linux (Engine + EngineTest). On Windows, keep using Primal.slnx / the .vcxproj files.

cmake_minimum_required(VERSION 3.28)
project(Primal LANGUAGES C CXX)

if (WIN32)
    message(FATAL_ERROR "On Windows, build with Primal.slnx (Visual Studio / Rider). CMake is used for the Linux build.")
endif ()

# The standard itself (cxx_std_23) comes from primal::build_settings; this keeps it -std=c++23, not gnu++23.
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Programs find libPrimalEngine.so next to themselves (x64/<Config>/), wherever that folder is.
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN")

if (NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif ()

set(PRIMAL_ENGINE_TEST "ENTITY_COMPONENTS" CACHE STRING "Which EngineTest test to build (ENTITY_COMPONENTS, WINDOW, RENDERER, SURFACES, EDITOR_UI)")
set_property(CACHE PRIMAL_ENGINE_TEST PROPERTY STRINGS ENTITY_COMPONENTS WINDOW RENDERER SURFACES EDITOR_UI)
option(PRIMAL_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (-Werror)" ON)
option(PRIMAL_ENABLE_SANITIZERS "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(PRIMAL_ENABLE_TSAN "Build with ThreadSanitizer (not together with PRIMAL_ENABLE_SANITIZERS)" OFF)
option(PRIMAL_ENABLE_COVERAGE "Build with clang's source-based code coverage (Tools/CI/ci.sh coverage)" OFF)

# Programs and shared libraries go to x64/<Config>/, like the MSBuild build. Static libraries stay in the build
# folder: each preset links its own, so a clang build never picks up a GCC or sanitizer build's archive.
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>")

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(PrimalDependencies)
include(PrimalBuildSettings)
include(PrimalReflection)

add_subdirectory(ReflectionTool)
add_subdirectory(Engine)
add_subdirectory(ShaderCompilerTool)
add_subdirectory(ContentTools)
add_subdirectory(PrimalImport)
add_subdirectory(Editor)
add_subdirectory(EngineTest)

# The automated tests (doctest), also registered with CTest.
enable_testing()
add_subdirectory(UnitTests)

# The graphics tests: they open windows and render, so they need a display and a GPU (Xvfb and lavapipe will do).
add_subdirectory(GraphicsTests)

# Self-contained header check (target header_check, not built by default).
include(PrimalHeaderCheck)
