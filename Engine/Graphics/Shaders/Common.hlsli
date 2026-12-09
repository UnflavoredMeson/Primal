// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#ifndef PRIMAL_COMMON_HLSLI
#define PRIMAL_COMMON_HLSLI

// Binding contract: shader parameters use register(bN/tN/uN/sN, space0) with N < 100. D3D12 binds these
// resources as root parameters; Vulkan maps them to set 0 at binding N + 0/100/200/300. Root-constant buffers are
// uniform buffers on Vulkan. Other resources are bindless through ResourceDescriptorHeap[i] (Vulkan set 1, binding 2)
// with the resource type in the cast, such as Texture2D<float4>(ResourceDescriptorHeap[i]). Only space0 is supported.
// Buffer layout follows D3D12 rules on both backends (-fvk-use-dx-layout); shared structs live in CommonTypes.hlsli
// and are checked against C++ on every build.
#include "CommonConstants.hlsli"
#include "CommonTypes.hlsli"
#include "CommonFunctions.hlsli"

#endif