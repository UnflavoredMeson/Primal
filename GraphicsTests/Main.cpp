// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.

// The test runner of the graphics tests: doctest's implementation and its main(). The tests are in the other .cpp
// files of this folder. They open windows and render with the backend PRIMAL_GRAPHICS names (Vulkan by default on
// Linux, D3D12 on Windows), so they need a display and a device: Vulkan 1.3, or D3D12 (WARP will do). On Linux a
// virtual display (Xvfb) and a software device (lavapipe) will do, which is what CI uses.
#include "Common/PlatformDetection.h"
#include "Platform/Platform.h"

#if PRIMAL_PLATFORM_WINDOWS
#include <objbase.h>
#endif

#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

import primal.jobs;

auto main(const int argc, char **argv) -> int
{
#if PRIMAL_PLATFORM_WINDOWS
    const HRESULT com_result{CoInitializeEx(nullptr, COINIT_MULTITHREADED)};
    if (FAILED(com_result) && com_result != RPC_E_CHANGED_MODE)
    {
        return 1;
    }
#endif

    // The engine finds its shaders relative to the executable, and the tests find the shader pack there too.
    if (!primal::platform::set_current_directory_to_executable_path())
    {
        return 1;
    }

    // The renderer uses the job system; PRIMAL_JOBS=0 runs it inline.
    if (!primal::jobs::initialize())
    {
        return 1;
    }

    doctest::Context context;
    context.applyCommandLine(argc, argv);
    const int result{context.run()};

    primal::jobs::shutdown();

#if PRIMAL_PLATFORM_WINDOWS
    if (SUCCEEDED(com_result))
    {
        CoUninitialize();
    }
#endif

    return result;
}
