// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Core/Log.h"
#include "Test.h"

#if TEST_ENTITY_COMPONENTS
#include "TestEntityComponents.h"
#elif TEST_WINDOW
#include "TestWindow.h"
#elif TEST_RENDERER
#include "TestRenderer.h"
#elif TEST_SURFACES
#include "TestSurfaces.h"
#elif TEST_EDITOR_UI
#include "TestEditorUi.h"
#else
#error One of the tests need to be enabled
#endif

#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"

#if PRIMAL_PLATFORM_WINDOWS
#include <Windows.h>
#include <crtdbg.h>
#endif

import primal.frame;
import primal.jobs;

namespace
{

auto initialize_logging() -> void
{
    primal::log::initialize();
    if (!primal::log::open_file("EngineTest.log"))
    {
        primal::log::error(primal::log::Category::test, "Failed to open EngineTest.log");
    }
}

auto shutdown_logging() -> void
{
    primal::log::shutdown();
    primal::log::close_file();
}

auto run_test(const bool working_directory_set) -> int
{
    initialize_logging();
    if (!working_directory_set)
    {
        primal::log::warning(
            primal::log::Category::test, "Failed to set the working directory to the executable path.");
    }
    const bool jobs_initialized{primal::jobs::initialize()};
    EngineTest test{};
    const bool initialized{jobs_initialized && test.initialize()};
    if (initialized)
    {
#if TEST_ENTITY_COMPONENTS
        test.run(0.f);
#else
        TimeIt timer{};
        while (primal::platform::pump_events())
        {
            timer.begin();
            const float dt{timer.dt_avg()};
            primal::frame::run(dt, [&test, dt] { test.run(dt); });
            timer.end();
        }
#endif
    }
    test.shutdown();
    // The result is read before the log is closed, so a failure's message lands in the log file.
    const int result{initialized ? test.result() : 1};
    if (jobs_initialized)
    {
        primal::jobs::shutdown();
    }
    shutdown_logging();
    return result;
}

}

#if PRIMAL_PLATFORM_WINDOWS
// NOLINTNEXTLINE(modernize-use-trailing-return-type): WinMain has a platform-defined signature.
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
#if defined(_DEBUG)
    ::_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
    // When a leak is detected, call _CrtSetBreakAlloc(N) with leak number N to
    // break at leak site.
#endif

    return run_test(primal::platform::set_current_directory_to_executable_path());
}

#elif PRIMAL_PLATFORM_LINUX

// NOTE: there is no _CrtSetDbgFlag on Linux. For leak checking, configure with
//       -DPRIMAL_ENABLE_SANITIZERS=ON (AddressSanitizer includes LeakSanitizer).
auto main() -> int
{
    return run_test(primal::platform::set_current_directory_to_executable_path());
}
#endif
