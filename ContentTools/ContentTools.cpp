// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported to the static ContentTools library by Charles Smith (2026).
#include "ContentTools.h"

#include "EnvMapProcessing.h"
#include "VulkanCompute.h"

auto primal::tools::shutdown_content_tools() -> void
{
    primal::tools::ibl::shutdown();
    primal::tools::gpu::shutdown();
}
