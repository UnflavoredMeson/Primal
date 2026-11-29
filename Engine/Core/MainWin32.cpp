// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "CommonHeaders.h"
#if PRIMAL_PLATFORM_WINDOWS
#include "Core/Log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <crtdbg.h>

#include <cwchar>

#ifndef USE_WITH_EDITOR

namespace
{

auto set_current_directory_to_executable_path() -> bool
{
    wchar_t executable_path[MAX_PATH]{};
    constexpr DWORD path_buffer_size{static_cast<DWORD>(_countof(executable_path))};
    const DWORD path_length{::GetModuleFileNameW(nullptr, executable_path, path_buffer_size)};
    if (path_length == 0 || path_length >= path_buffer_size)
    {
        return false;
    }

    wchar_t *const path_separator{std::wcsrchr(executable_path, L'\\')};
    if (!path_separator)
    {
        return false;
    }

    *path_separator = L'\0';
    return ::SetCurrentDirectoryW(executable_path) != FALSE;
}

}

extern auto engine_initialize() -> bool;
extern auto engine_update() -> void;
extern auto engine_shutdown() -> void;

// NOLINTNEXTLINE(modernize-use-trailing-return-type): calling convention (keeps the classic return type, T02)
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
#if _DEBUG
    ::_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

    const bool working_directory_set{set_current_directory_to_executable_path()};
    primal::log::initialize();
    primal::log::open_file("primal.log");
    if (!working_directory_set)
    {
        primal::log::warning(
            primal::log::Category::core, "Failed to set the working directory to the executable path.");
    }

    if (::engine_initialize())
    {
        MSG message{};
        bool is_running{true};
        while (is_running)
        {
            while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                {
                    is_running = false;
                    break;
                }

                ::TranslateMessage(&message);
                ::DispatchMessageW(&message);
            }

            if (is_running)
            {
                ::engine_update();
            }
        }
    }
    ::engine_shutdown();
    primal::log::shutdown();
    primal::log::close_file();
    return 0;
}

#endif
#endif
