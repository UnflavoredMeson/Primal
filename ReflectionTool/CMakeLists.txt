# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

add_library(PrimalReflectTool STATIC ReflectParser.cpp ReflectWriter.cpp)
target_include_directories(PrimalReflectTool PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(PrimalReflectTool PUBLIC primal::build_settings)

add_executable(PrimalReflectGen Main.cpp)
target_link_libraries(PrimalReflectGen PRIVATE PrimalReflectTool)
set_target_properties(PrimalReflectGen PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>")