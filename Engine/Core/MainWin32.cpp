// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "CommonHeaders.h"
#if PRIMAL_PLATFORM_WINDOWS
#include "Core/Log.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <crtdbg.h>

import primal.jobs;

#ifndef USE_WITH_EDITOR

PRIMAL_API auto engine_initialize() -> bool;
PRIMAL_API auto engine_update() -> void;
PRIMAL_API auto engine_shutdown() -> void;

// NOLINTNEXTLINE(modernize-use-trailing-return-type): calling convention (keeps the classic return type, T02)
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
#if defined(_DEBUG)
    ::_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

    const bool working_directory_set{primal::platform::set_current_directory_to_executable_path()};
    primal::log::initialize();
    primal::log::open_file("primal.log");
    primal::jobs::initialize();

    if (!working_directory_set)
    {
        primal::log::warning(
            primal::log::Category::core, "Failed to set the working directory to the executable path.");
    }

    if (::engine_initialize())
    {
        bool is_running{true};
        while (is_running)
        {
            is_running = primal::platform::pump_events();

            if (is_running)
            {
                ::engine_update();
            }
        }
    }
    ::engine_shutdown();
    primal::jobs::shutdown();
    primal::log::shutdown();
    primal::log::close_file();
    return 0;
}

#endif
#endif
