// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

// Shared by the graphics backends. Vulkan shaders use DX layout so these C++ storage types match HLSL on both.
namespace primal::graphics::hlsl
{

using float4x4 = math::m4x4a;
using float4 = math::v4;
using float3 = math::v3;
using float2 = math::v2;
using uint4 = math::u32v4;
using uint3 = math::u32v3;
using uint2 = math::u32v2;
using uint = u32;

#include "CommonConstants.hlsli"
#include "CommonTypes.hlsli"

#undef PRIMAL_SHARED_CONSTANT
}
