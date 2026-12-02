// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "CommonHeaders.h"
#if PRIMAL_PLATFORM_LINUX
#include "EngineAPI/Input.h"

union SDL_Event;

namespace primal::input
{
// Updates the input state from an SDL keyboard, mouse button, mouse motion or mouse wheel event.
// Other events are ignored.
PRIMAL_API auto process_input_event(const SDL_Event &event) -> void;

// Maps an SDL_Scancode to an input code. Returns InputCode::invalid for unmapped keys.
PRIMAL_API auto map_scancode(u32 scancode) -> InputCode;

// Currently held modifier keys as ModifierKey::Key flags.
PRIMAL_API auto modifier_keys() -> u32;
}

#endif
