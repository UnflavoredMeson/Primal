// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#include "EditorApp.h"
#include "Platform/PlatformTypes.h"

#if PRIMAL_PLATFORM_WINDOWS && defined(_DEBUG)
#include <crtdbg.h>
#endif

#if PRIMAL_PLATFORM_WINDOWS
// NOLINTNEXTLINE(modernize-use-trailing-return-type): calling convention
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
#if defined(_DEBUG)
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif
    return primal::editor::app::run();
}
#else
auto main() -> int
{
    return primal::editor::app::run();
}
#endif
