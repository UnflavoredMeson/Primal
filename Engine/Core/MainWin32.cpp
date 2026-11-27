// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#ifdef _WIN64
#include "CommonHeaders.h"

#include <filesystem>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <crtdbg.h>

namespace
{
// TODO: we might want to have an IO utility header/library and move this function in there.
auto set_current_directory_to_executable_path() -> std::filesystem::path
{
    // set the working directory to the executable path
    wchar_t path[MAX_PATH]{};
    const u32 length{GetModuleFileName(0, &path[0], MAX_PATH)};
    if (!length || GetLastError() == ERROR_INSUFFICIENT_BUFFER)
    {
        return {};
    }
    const std::filesystem::path p{path};
    std::filesystem::current_path(p.parent_path());
    return std::filesystem::current_path();
}

}

#ifndef USE_WITH_EDITOR

extern auto engine_initialize() -> bool;
extern auto engine_update() -> void;
extern auto engine_shutdown() -> void;

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
#if _DEBUG
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

    set_current_directory_to_executable_path();

    if (engine_initialize())
    {
        MSG msg{};
        bool is_running{true};
        while (is_running)
        {
            while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
                is_running &= (msg.message != WM_QUIT);
            }

            engine_update();
        }
    }
    engine_shutdown();
    return 0;
}

#endif
#endif
