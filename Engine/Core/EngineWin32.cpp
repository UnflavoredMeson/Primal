// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#if !defined(SHIPPING) && PRIMAL_PLATFORM_WINDOWS
#include "Components/Script.h"
#include "Content/ContentLoader.h"
#include "Core/Log.h"
#include "EngineAPI/Actor.h"
#include "Graphics/Renderer.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"

#include <thread>

using namespace primal;
namespace
{

graphics::RenderSurface game_window{};

auto window_event_handler(const platform::WindowEvent &event) -> void
{
    switch (event.type)
    {
        case platform::WindowEvent::Type::closed:
        {
            platform::post_quit();
            break;
        }
        case platform::WindowEvent::Type::key_down:
            if (event.key == input::InputCode::key_return && (event.modifiers & input::ModifierKey::alt))
            {
                game_window.window.set_fullscreen(!game_window.window.is_fullscreen());
            }
            break;
        default: break;
    }
}

}

PRIMAL_API auto engine_initialize() -> bool
{
    if (const auto load_result{content::load_game()}; !load_result)
    {
        log::error(
            log::Category::content, "Game initialization failed: {}", content::load_error_message(load_result.error()));
        return false;
    }

    const platform::WindowInitInfo info{
        .callback = &window_event_handler,
        .caption = "Primal Game", // TODO: get the game name from the loaded game file
    };

    game_window.window = platform::create_window(&info);
    return game_window.window.is_valid();
}

PRIMAL_API auto engine_update() -> void
{
    script::update(10.f);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

PRIMAL_API auto engine_shutdown() -> void
{
    platform::remove_window(game_window.window.get_id());
    actor::destroy_all();
    script::end_game_scripts();
    content::unload_game();
}
#endif
