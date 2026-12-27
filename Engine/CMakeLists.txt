# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

add_library(Engine SHARED)

# Platform-neutral sources.
target_sources(Engine PRIVATE
        Core/Log.cpp
        ECS/World.cpp
        Reflection/Reflection.cpp
        Actors/Actor.cpp
        Actors/Messages.cpp
        Actors/Prefab.cpp
        Actors/References.cpp
        Components/Entity.cpp
        Components/Script.cpp
        Components/Transform.cpp
        Content/ContentLoader.cpp
        Content/ContentToEngine.cpp
        Content/EngineShaderBlob.cpp
        Content/ShaderPack.cpp
        Core/Frame.cpp
        Core/Jobs.cpp
        Graphics/Camera.cpp
        Graphics/Lights.cpp
        Graphics/Picking.cpp
        Graphics/Readback.cpp
        Graphics/Renderer.cpp
        Graphics/Scene.cpp
        Input/Input.cpp
        Platform/Process.cpp
        Utilities/Math.cpp
)

# Named modules (import primal.jobs;). A new module's interface unit goes here; its .cpp goes above.
target_sources(Engine PUBLIC FILE_SET CXX_MODULES BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} FILES
        Core/Frame.ixx
        Core/Jobs.ixx
        Content/ShaderPack.ixx
)

# Linux platform layer (SDL3). Window.cpp is compiled through PlatformLinux.cpp (IncludeWindowCpp.h).
target_sources(Engine PRIVATE
        Input/InputSDL.cpp
        Platform/DialogsLinux.cpp
        Platform/FileActionsLinux.cpp
        Platform/PlatformLinux.cpp
)

target_include_directories(Engine PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/Common
)

# The Vulkan backend. The functions are loaded at runtime (VK_NO_PROTOTYPES), so only the headers are linked.
target_sources(Engine PRIVATE
        Graphics/Vulkan/VulkanContent.cpp
        Graphics/Vulkan/VulkanCore.cpp
        Graphics/Vulkan/VulkanEntityPass.cpp
        Graphics/Vulkan/VulkanGPass.cpp
        Graphics/Vulkan/VulkanLight.cpp
        Graphics/Vulkan/VulkanLightCulling.cpp
        Graphics/Vulkan/VulkanPostProcess.cpp
        Graphics/Vulkan/VulkanHelpers.cpp
        Graphics/Vulkan/VulkanInterface.cpp
        Graphics/Vulkan/VulkanLoader.cpp
        Graphics/Vulkan/VulkanMemoryAllocator.cpp
        Graphics/Vulkan/VulkanResources.cpp
        Graphics/Vulkan/VulkanShaders.cpp
        Graphics/Vulkan/VulkanSurface.cpp
        Graphics/Vulkan/VulkanUiPass.cpp
        Graphics/Vulkan/VulkanUpload.cpp
)

target_link_libraries(Engine PUBLIC
        primal::build_settings
        primal::sal
        Microsoft::DirectXMath
        SDL3::SDL3
        Vulkan::Headers
)

target_link_libraries(Engine PRIVATE
        ${CMAKE_DL_LIBS}
        primal::vma
)

# The Vulkan headers are in the engine's public include path, so every user of the engine needs them too.
target_compile_definitions(Engine PUBLIC VK_NO_PROTOTYPES)

set_target_properties(Engine PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        OUTPUT_NAME PrimalEngine
        DEFINE_SYMBOL PRIMAL_ENGINE_EXPORTS
        LIBRARY_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
        ARCHIVE_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)

primal_reflect(Engine PUBLIC Components/Transform.h EngineAPI/RenderComponents.h EngineAPI/RenderParts.h)

add_library(EngineMain STATIC Core/MainLinux.cpp)
target_link_libraries(EngineMain PUBLIC Engine)
set_target_properties(EngineMain PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>"
)
