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

# DirectXMath includes <sal.h>, which only exists on Windows. Provide a minimal stub elsewhere.
add_library(primal_sal_stub INTERFACE)
add_library(primal::sal ALIAS primal_sal_stub)
target_include_directories(primal_sal_stub SYSTEM INTERFACE "${PROJECT_SOURCE_DIR}/Engine/ThirdParty/sal")
