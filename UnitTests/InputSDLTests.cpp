// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Input/InputSDL.h"

#if PRIMAL_PLATFORM_LINUX
#include <SDL3/SDL.h>
#include <doctest.h>

#include <utility>

using namespace primal;

TEST_SUITE_BEGIN("SDL input mapping");

TEST_CASE("SDL scancodes map to engine keys")
{
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_A)) == input::InputCode::key_a);
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_7)) == input::InputCode::key_7);
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_KP_ENTER)) == input::InputCode::key_return);
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_LSHIFT)) == input::InputCode::key_left_shift);
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_F12)) == input::InputCode::key_f12);
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_KP_PLUS)) == input::InputCode::key_add);
}

TEST_CASE("unknown SDL scancodes map to invalid")
{
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_UNKNOWN)) == input::InputCode::invalid);
    CHECK(input::map_scancode(std::to_underlying(SDL_SCANCODE_APPLICATION)) == input::InputCode::invalid);
}

TEST_CASE("SDL key events update the engine input state")
{
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = SDL_SCANCODE_B;
    input::process_input_event(event);

    input::InputValue value{};
    input::get(input::InputSource::keyboard, input::InputCode::key_b, value);
    CHECK(value.current.x == 1.f);

    event.type = SDL_EVENT_KEY_UP;
    input::process_input_event(event);
    input::get(input::InputSource::keyboard, input::InputCode::key_b, value);
    CHECK(value.current.x == 0.f);
}

TEST_CASE("SDL modifier events preserve the generic key while either side is held")
{
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = SDL_SCANCODE_LSHIFT;
    input::process_input_event(event);

    input::InputValue value{};
    input::get(input::InputSource::keyboard, input::InputCode::key_shift, value);
    CHECK(value.current.x == 1.f);
    CHECK((input::modifier_keys() & input::ModifierKey::left_shift) != 0);

    event.key.scancode = SDL_SCANCODE_RSHIFT;
    input::process_input_event(event);
    event.type = SDL_EVENT_KEY_UP;
    event.key.scancode = SDL_SCANCODE_LSHIFT;
    input::process_input_event(event);
    input::get(input::InputSource::keyboard, input::InputCode::key_shift, value);
    CHECK(value.current.x == 1.f);

    event.key.scancode = SDL_SCANCODE_RSHIFT;
    input::process_input_event(event);
    input::get(input::InputSource::keyboard, input::InputCode::key_shift, value);
    CHECK(value.current.x == 0.f);
    CHECK(input::modifier_keys() == input::ModifierKey::none);
}

TEST_CASE("SDL mouse events update position and wheel input")
{
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = 34.f;
    event.motion.y = 56.f;
    input::process_input_event(event);

    input::InputValue value{};
    input::get(input::InputSource::mouse, input::InputCode::mouse_position, value);
    CHECK(value.current.x == 34.f);
    CHECK(value.current.y == 56.f);

    event = {};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = 34.f;
    event.button.y = 56.f;
    input::process_input_event(event);
    input::get(input::InputSource::mouse, input::InputCode::mouse_left, value);
    CHECK(value.current.x == 34.f);
    CHECK(value.current.y == 56.f);
    CHECK(value.current.z == 1.f);

    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    input::process_input_event(event);
    input::get(input::InputSource::mouse, input::InputCode::mouse_left, value);
    CHECK(value.current.z == 0.f);

    event = {};
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.y = 1.f;
    input::process_input_event(event);
    input::get(input::InputSource::mouse, input::InputCode::mouse_wheel, value);
    CHECK(value.current.x == 120.f);
}

TEST_SUITE_END();

#endif
