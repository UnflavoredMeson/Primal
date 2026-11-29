# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

add_library(Engine STATIC)

# Platform-neutral sources.
target_sources(Engine PRIVATE
        Core/Log.cpp
        Components/Entity.cpp
        Components/Geometry.cpp
        Components/Script.cpp
        Components/Transform.cpp
        Content/ContentToEngine.cpp
        Graphics/Renderer.cpp
        Input/Input.cpp
)

# The Win32 platform layer and the Direct3D 12 backend are Windows-only and not part of this build.

target_include_directories(Engine PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/Common
)

target_link_libraries(Engine PUBLIC
        primal::build_settings
        primal::sal
        Microsoft::DirectXMath
)

# PIC so the engine can become a shared library without changing how its code is compiled.
set_target_properties(Engine PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        OUTPUT_NAME engine
)
