// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

// Dear ImGui's user configuration (IMGUI_USER_CONFIG), seen by ImGui's sources and by every file that includes imgui.h.

// The editor uses only current ImGui API.
#define IMGUI_DISABLE_OBSOLETE_FUNCTIONS

// ImTextureID holds an engine texture id (graphics::add_texture()), and 0 is a valid one.
#define ImTextureID_Invalid ((ImTextureID) - 1)

// Characters outside the Basic Multilingual Plane (emoji, rarer CJK) survive text input and the font atlas.
#define IMGUI_USE_WCHAR32

// FreeType renders the fonts (hinted, sharper at small sizes than stb_truetype); Theme.cpp picks its hinting.
#define IMGUI_ENABLE_FREETYPE
