// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#if PRIMAL_PLATFORM_WINDOWS

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "EngineAPI/Input.h"

#include <Windows.h>

namespace primal::input
{

auto process_input_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) -> void;

// Maps a virtual key code to an input code. Returns InputCode::invalid for unmapped keys.
auto map_virtual_key(u32 virtual_key) -> InputCode;

// Currently held modifier keys as ModifierKey::Key flags.
auto modifier_keys() -> u32;

}

#endif
