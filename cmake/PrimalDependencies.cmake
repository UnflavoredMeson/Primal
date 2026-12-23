# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Third-party dependencies for the CMake build, downloaded at configure time and checked against a SHA-256.
# Keep the versions and hashes the same as in msbuild/PrimalDependencies.targets.

include(FetchContent)

# DirectXMath (header-only). Always the pinned download, never a system install, so both build systems use the
# same version. SYSTEM makes its headers -isystem: its own warnings don't break -Werror.
FetchContent_Declare(DirectXMath
        URL      https://github.com/microsoft/DirectXMath/archive/refs/tags/jun2026.zip
        URL_HASH SHA256=d1595ddbb53583485126968465a7a6a770c8280c4519ba5d7a69af34a9ab4fe6
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SYSTEM
)
# DirectXMath's own tests are not built; BUILD_TESTING stays as it is for the rest of the project.
block(SCOPE_FOR VARIABLES)
    set(BUILD_TESTING OFF)
    FetchContent_MakeAvailable(DirectXMath)
endblock()

if (NOT TARGET Microsoft::DirectXMath)
    add_library(Microsoft::DirectXMath ALIAS DirectXMath)
endif ()
# Third-party headers: include them as system headers so their warnings (e.g. GCC -Wunused-but-set-variable in
# DirectXMathMatrix.inl) aren't reported. (FetchContent's SYSTEM option doesn't reach this INTERFACE target.)
if(TARGET DirectXMath)
    get_target_property(_dxmath_includes DirectXMath INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(DirectXMath PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_dxmath_includes}")
endif()

# doctest (one header) for UnitTests. Downloaded, not vendored. UnitTests/UnitTests.vcxproj downloads the same file
# with the same hash: change the version in both.
FetchContent_Declare(doctest
        URL      https://raw.githubusercontent.com/doctest/doctest/v2.5.3/doctest/doctest.h
        URL_HASH SHA256=cfd518a3ef90f67e1f3ba514df23fb3627437de1a2feeba78cf5062a40021421
        DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_MakeAvailable(doctest)
add_library(primal_doctest INTERFACE)
add_library(primal::doctest ALIAS primal_doctest)
# SYSTEM: no warnings from it.
target_include_directories(primal_doctest SYSTEM INTERFACE "${doctest_SOURCE_DIR}")

# ufbx (one C file and its header) for ContentTools' FBX import. Downloaded, not vendored. Keep these pins in sync
# with msbuild/PrimalDependencies.targets.
FetchContent_Declare(ufbx_header
        URL      https://raw.githubusercontent.com/ufbx/ufbx/v0.23.1/ufbx.h
        URL_HASH SHA256=f787be529af577efc04f3e3e735844a08556718dbb613d1211c2b313d72895dc
        DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_Declare(ufbx_source
        URL      https://raw.githubusercontent.com/ufbx/ufbx/v0.23.1/ufbx.c
        URL_HASH SHA256=4a956c26a708e40d82ecb0aeaee54da709d5ba7c144c9642174970059bda7e1d
        DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_MakeAvailable(ufbx_header ufbx_source)

# MikkTSpace (one C file and its header) for ContentTools' tangents. Its repository has no release tags, so pin the
# commit. Keep these pins in sync with msbuild/PrimalDependencies.targets.
FetchContent_Declare(mikktspace_header
        URL      https://raw.githubusercontent.com/mmikk/MikkTSpace/3e895b49d05ea07e4c2133156cfa94369e19e409/mikktspace.h
        URL_HASH SHA256=17fc433894f24c73753d548086cc4d8c5c0379f4a6edfb98b5da243e4f0bc3d0
        DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_Declare(mikktspace_source
        URL      https://raw.githubusercontent.com/mmikk/MikkTSpace/3e895b49d05ea07e4c2133156cfa94369e19e409/mikktspace.c
        URL_HASH SHA256=de87e74107df766ce68108801262bd8d53899414236b59810509a8fc2a51e288
        DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_MakeAvailable(mikktspace_header mikktspace_source)

# DirectXTex supplies CPU image loading, mip generation and BC compression. Its own CMake project is not used.
FetchContent_Declare(directxtex
        URL      https://github.com/microsoft/DirectXTex/archive/refs/tags/may2026.tar.gz
        URL_HASH SHA256=204ae68a66fb15d87867d836efbac9ae5aa799ca2a1867024d96a8168fa3651f
        SOURCE_SUBDIR not-built
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(directxtex)

# The Vulkan Memory Allocator (one header) for the Vulkan backend's memory. Downloaded, not vendored. Keep this pin in
# sync with msbuild/PrimalDependencies.targets.
FetchContent_Declare(vulkan_memory_allocator
        URL      https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/refs/tags/v3.5.0.zip
        URL_HASH SHA256=9674db0a02fa45a55894c1d277d8474a4e0064459dc8b44afbbe83ce0a0dda46
        SOURCE_SUBDIR not-built
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(vulkan_memory_allocator)
add_library(primal_vma INTERFACE)
add_library(primal::vma ALIAS primal_vma)
# SYSTEM: the third-party header's warnings aren't ours.
target_include_directories(primal_vma SYSTEM INTERFACE "${vulkan_memory_allocator_SOURCE_DIR}/include")

# These are only needed by the Linux build. Windows gets DirectX headers from its SDK and uses WIC instead of stb.
if (NOT WIN32)
    FetchContent_Declare(directx_headers
            URL      https://github.com/microsoft/DirectX-Headers/archive/refs/tags/v1.721.2.tar.gz
            URL_HASH SHA256=b736c311057f2b426eb465d4e7867da4eb4e76d69be27f45bfa359189f97c0b0
            SOURCE_SUBDIR not-built
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_Declare(stb_image
            URL      https://raw.githubusercontent.com/nothings/stb/6b5799bae8a1fe3792691ef4b72ae26434c3e799/stb_image.h
            URL_HASH SHA256=dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020
            DOWNLOAD_NO_EXTRACT TRUE
    )
    FetchContent_MakeAvailable(directx_headers stb_image)
endif ()

# SDL3 (system package) for standalone windows, input and the event loop.
find_package(SDL3 3.2 REQUIRED CONFIG COMPONENTS SDL3-shared)

# Vulkan functions are loaded at runtime; only the headers are linked by ContentTools and the engine.
find_package(Vulkan 1.3 REQUIRED)

# DirectXMath includes <sal.h>, which only exists on Windows. Provide a minimal stub elsewhere.
add_library(primal_sal_stub INTERFACE)
add_library(primal::sal ALIAS primal_sal_stub)
target_include_directories(primal_sal_stub SYSTEM INTERFACE "${PROJECT_SOURCE_DIR}/Engine/ThirdParty/sal")

# Dear ImGui (docking branch) for the editor's UI (Editor/UI/ builds its sources). Downloaded, not vendored. Keep the
# version and hash in sync with msbuild/PrimalDependencies.targets.
FetchContent_Declare(imgui
        URL      https://github.com/ocornut/imgui/archive/refs/tags/v1.93.0-docking.zip
        URL_HASH SHA256=302ccb19cf6ff803ebc970b4f96d59c95dd3a32169453ad5c503cab67c057992
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR not-built
)
FetchContent_MakeAvailable(imgui)
