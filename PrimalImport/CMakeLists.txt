# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

add_executable(PrimalImport Main.cpp Arguments.cpp Import.cpp Batch.cpp)
target_include_directories(PrimalImport PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(PrimalImport PRIVATE ContentTools Engine)