// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#if !defined(PRIMAL_COMMON_HLSLI) && !defined(__cplusplus)
#error Do not include this header directly in shader files. Only include this file via Common.hlsli.
#endif

#ifdef __cplusplus
#define PRIMAL_SHARED_CONSTANT inline constexpr
#else
#define PRIMAL_SHARED_CONSTANT static const
#endif

// NOLINTBEGIN(readability-identifier-naming, modernize-use-std-numbers): HLSL names and literals
PRIMAL_SHARED_CONSTANT float PI = 3.1415926535897932384626433832795f;

// Material constants
PRIMAL_SHARED_CONSTANT float MaxEmissiveIntensity = 10000.f;

// Light types
PRIMAL_SHARED_CONSTANT uint LIGHT_TYPE_DIRECTIONAL_LIGHT = 0;
PRIMAL_SHARED_CONSTANT uint LIGHT_TYPE_POINT_LIGHT = 1;
PRIMAL_SHARED_CONSTANT uint LIGHT_TYPE_SPOTLIGHT = 2;
PRIMAL_SHARED_CONSTANT uint LightCullingTileSize = 32;
PRIMAL_SHARED_CONSTANT uint MaxAverageLightsPerTile = 256;
// NOLINTEND(readability-identifier-naming, modernize-use-std-numbers)