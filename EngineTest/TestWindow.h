// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Platform/Platform.h"
#include "../Platform/PlatformTypes.h"
#include "Core/Log.h"
#include "Test.h"

#include <array>

namespace
{

constexpr std::size_t window_count{4};
std::array<primal::platform::Window, window_count> windows{};

auto window_event_handler(const primal::platform::WindowEvent &event) -> void
{
    if (event.type == primal::platform::WindowEvent::Type::closed)
    {
        bool all_closed{true};
        for (const auto &window : windows)
        {
            if (window.is_valid() && !window.is_closed())
            {
                all_closed = false;
                break;
            }
        }
        if (all_closed)
        {
            primal::platform::post_quit();
        }
        return;
    }

    if (event.type == primal::platform::WindowEvent::Type::key_down &&
        event.key == primal::input::InputCode::key_return && (event.modifiers & primal::input::ModifierKey::alt))
    {
        for (const auto &window : windows)
        {
            if (window.get_id() == event.window)
            {
                window.set_fullscreen(!window.is_fullscreen());
                return;
            }
        }
    }
}

}

class EngineTest : public Test
{
  public:
    auto initialize() -> bool override
    {
        constexpr std::array info{
            primal::platform::WindowInitInfo{
                .callback = &window_event_handler,
                .caption = "Test window 1",
                .left = 20,
                .top = 20,
                .width = 400,
                .height = 800,
            },
            primal::platform::WindowInitInfo{
                .callback = &window_event_handler,
                .caption = "Test window 2",
                .left = 440,
                .top = 20,
                .width = 800,
                .height = 400,
            },
            primal::platform::WindowInitInfo{
                .callback = &window_event_handler,
                .caption = "Test window 3",
                .left = 440,
                .top = 440,
                .width = 400,
                .height = 400,
            },
            primal::platform::WindowInitInfo{
                .callback = &window_event_handler,
                .caption = "Test window 4",
                .left = 860,
                .top = 440,
                .width = 800,
                .height = 600,
            },
        };
        static_assert(info.size() == window_count);

        for (std::size_t index{0}; index < windows.size(); ++index)
        {
            windows[index] = primal::platform::create_window(&info[index]);
            if (!windows[index].is_valid())
            {
                return false;
            }

            const u32 width{windows[index].width()};
            const u32 height{windows[index].height()};
            primal::log::info(
                primal::log::Category::test,
                "{}: requested {}x{} pixels, got {}x{} pixels (display scale {:.2f})",
                info[index].caption,
                info[index].width,
                info[index].height,
                width,
                height,
                windows[index].display_scale());
            if (width != static_cast<u32>(info[index].width) || height != static_cast<u32>(info[index].height))
            {
                primal::log::error(
                    primal::log::Category::test, "EngineTest window size does not match the requested pixel size.");
                return false;
            }
        }
        return true;
    }

    auto run([[maybe_unused]] const float dt) -> void override
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    auto shutdown() -> void override
    {
        for (const auto &window : windows)
        {
            if (window.is_valid())
            {
                primal::platform::remove_window(window.get_id());
            }
        }
    }
};
