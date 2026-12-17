// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common.hlsli"

ConstantBuffer<GlobalShaderData>                GlobalData      : register(b0, space0);
ConstantBuffer<LightCullingDispatchParameters>  ShaderParams    : register(b1, space0);
RWStructuredBuffer<Frustum>                     Frustums        : register(u0, space0);

[numthreads(LightCullingTileSize, LightCullingTileSize, 1)]
void ComputeGridFrustumsCS(uint3 DispatchThreadID : SV_DispatchThreadID)
{
    if (DispatchThreadID.x >= ShaderParams.NumThreads.x || DispatchThreadID.y >= ShaderParams.NumThreads.y) return;

    const float2 invViewDimensions = LightCullingTileSize / float2(GlobalData.ViewWidth, GlobalData.ViewHeight);
    const float2 topLeft = DispatchThreadID.xy * invViewDimensions;
    const float2 center = topLeft + (invViewDimensions * 0.5f);

    float3 topLeftVS = UnprojectUV(topLeft, 0, GlobalData.InvProjection).xyz;
    float3 centerVS = UnprojectUV(center, 0, GlobalData.InvProjection).xyz;

    // The cone's tangent: the tile's radius at the unprojected plane over the distance to it. The projection's
    // constants cannot give it: the reversed depth leaves the inverse projection's _m33 at zero, so the cone would
    // have no radius and only the lights directly in front of the tile would survive the culling.
    const float tileRadius = distance(centerVS, topLeftVS);
    const float planeDistance = abs(centerVS.z);
    Frustum frustum = { normalize(centerVS), tileRadius / planeDistance };

    // Store the computed frustum in global memory for thread IDs that are in bounds of the grid.
    Frustums[DispatchThreadID.x + (DispatchThreadID.y * ShaderParams.NumThreads.x)] = frustum;
}