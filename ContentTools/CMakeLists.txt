# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Geometry and platform-independent texture tools are built as separate static libraries.

# ufbx and MikkTSpace are compiled as C and inherit the project's sanitizer and build settings, but not third-party
# warnings.
add_library(primal_ufbx STATIC "${ufbx_source_SOURCE_DIR}/ufbx.c")
add_library(primal::ufbx ALIAS primal_ufbx)
target_include_directories(primal_ufbx SYSTEM PUBLIC "${ufbx_header_SOURCE_DIR}")
target_link_libraries(primal_ufbx PRIVATE primal::build_settings)
target_compile_options(primal_ufbx PRIVATE -w)
set_target_properties(primal_ufbx PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(primal_mikktspace STATIC "${mikktspace_source_SOURCE_DIR}/mikktspace.c")
add_library(primal::mikktspace ALIAS primal_mikktspace)
target_include_directories(primal_mikktspace SYSTEM PUBLIC "${mikktspace_header_SOURCE_DIR}")
target_link_libraries(primal_mikktspace PRIVATE primal::build_settings)
target_compile_options(primal_mikktspace PRIVATE -w)
set_source_files_properties("${mikktspace_source_SOURCE_DIR}/mikktspace.c" TARGET_DIRECTORY primal_mikktspace
        PROPERTIES COMPILE_OPTIONS -fno-sanitize=shift-exponent)
set_target_properties(primal_mikktspace PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(ContentToolsGeometry STATIC EnginePacking.cpp FbxImporter.cpp Geometry.cpp PrimitiveMesh.cpp)
target_include_directories(ContentToolsGeometry PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ContentToolsGeometry PUBLIC Engine PRIVATE primal::ufbx primal::mikktspace)

# DirectXTex's CPU sources. WIC is only used on Windows; texture compression uses the job system instead of OpenMP.
add_library(primal_directxtex STATIC
        "${directxtex_SOURCE_DIR}/DirectXTex/BC.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/BC4BC5.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/BC6HBC7.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexCompress.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexConvert.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexDDS.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexHDR.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexImage.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexMipmaps.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexMisc.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexNormalMaps.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexPMAlpha.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexResize.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexTGA.cpp"
        "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexUtil.cpp"
)
add_library(primal::directxtex ALIAS primal_directxtex)
target_include_directories(primal_directxtex SYSTEM PUBLIC
        "${directxtex_SOURCE_DIR}/DirectXTex"
        "${directx_headers_SOURCE_DIR}/include"
        "${directx_headers_SOURCE_DIR}/include/wsl/stubs"
)
target_compile_definitions(primal_directxtex PUBLIC USING_DIRECTX_HEADERS)
target_link_libraries(primal_directxtex PUBLIC primal::build_settings primal::sal Microsoft::DirectXMath)
target_compile_options(primal_directxtex PRIVATE -w -O2)
set_target_properties(primal_directxtex PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_SCAN_FOR_MODULES OFF)
get_target_property(primal_directxtex_sources primal_directxtex SOURCES)
set_source_files_properties(${primal_directxtex_sources} TARGET_DIRECTORY primal_directxtex
        PROPERTIES COMPILE_OPTIONS -fno-sanitize=undefined)

# Linux image decoding uses stb_image; Windows uses WIC.
add_library(primal_stb_image STATIC StbImage.c)
add_library(primal::stb_image ALIAS primal_stb_image)
target_include_directories(primal_stb_image SYSTEM PUBLIC "${stb_image_SOURCE_DIR}")
target_link_libraries(primal_stb_image PRIVATE primal::build_settings)
target_compile_options(primal_stb_image PRIVATE -w)
set_target_properties(primal_stb_image PROPERTIES POSITION_INDEPENDENT_CODE ON)

if (WIN32)
    target_sources(primal_directxtex PRIVATE "${directxtex_SOURCE_DIR}/DirectXTex/DirectXTexWIC.cpp")
    target_link_libraries(primal_directxtex PUBLIC windowscodecs ole32 uuid shlwapi)
endif ()

target_link_libraries(ContentToolsGeometry PRIVATE primal::directxtex)

add_library(ContentTools STATIC
        ContentTools.cpp
        TextureImporter.cpp
        ImageLoading.cpp
        EnvMapProcessing.cpp
        VulkanCompute.cpp
        NormalMapIdentification.cpp
        ../Engine/Graphics/Vulkan/VulkanLoader.cpp
)
target_include_directories(ContentTools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ContentTools PUBLIC ContentToolsGeometry primal::directxtex Vulkan::Headers PRIVATE primal::stb_image ${CMAKE_DL_LIBS})
target_compile_definitions(ContentTools PUBLIC VK_NO_PROTOTYPES)
add_dependencies(ContentTools EngineShaders)