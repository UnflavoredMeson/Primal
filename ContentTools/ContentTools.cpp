// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ContentTools.h"

#include "Common/PlatformDetection.h"
#include "EnvMapProcessing.h"
#include "VulkanCompute.h"

#if PRIMAL_PLATFORM_WINDOWS
#define PRIMAL_CONTENT_TOOLS_INTERFACE extern "C" __declspec(dllexport)
#else
#define PRIMAL_CONTENT_TOOLS_INTERFACE extern "C"
#endif

PRIMAL_CONTENT_TOOLS_INTERFACE void ShutDownContentTools()
{
    primal::tools::shutdown_content_tools();
}

auto primal::tools::shutdown_content_tools() -> void
{
    primal::tools::ibl::shutdown();
    primal::tools::gpu::shutdown();
}
