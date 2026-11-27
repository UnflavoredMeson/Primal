// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#if !defined(SHIPPING) && defined(_WIN64)
#include "Components/Script.h"
#include "Content/ContentLoader.h"
#include "Graphics/Renderer.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"

#include <thread>

using namespace primal;
namespace
{

graphics::render_surface game_window{};

LRESULT CALLBACK win_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
        case WM_DESTROY:
        {
            if (game_window.window.is_closed())
            {
                PostQuitMessage(0);
                return 0;
            }
        }
        break;
        case WM_SYSCHAR:
            if (wparam == VK_RETURN && (HIWORD(lparam) & KF_ALTDOWN))
            {
                game_window.window.set_fullscreen(!game_window.window.is_fullscreen());
                return 0;
            }
            break;
    }

    return DefWindowProc(hwnd, msg, wparam, lparam);
}

}

auto engine_initialize() -> bool
{
    if (!content::load_game())
    {
        return false;
    }

    platform::WindowInitInfo info{
        &win_proc, nullptr, L"Primal Game" // TODO: get the game name from the loaded game file
    };

    game_window.window = platform::create_window(&info);
    return game_window.window.is_valid();
}

auto engine_update() -> void
{
    script::update(10.f);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

auto engine_shutdown() -> void
{
    platform::remove_window(game_window.window.get_id());
    content::unload_game();
}
#endif
