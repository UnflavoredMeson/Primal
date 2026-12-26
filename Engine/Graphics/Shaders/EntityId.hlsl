// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common.hlsli"

// Draws a mesh with its entity's id in place of a color: picking, and the shape that an outline goes around.

ConstantBuffer<PerObjectData> PerObjectBuffer : register(b0, space0);
StructuredBuffer<float3>      VertexPositions : register(t0, space0);

float4 EntityIdVS(in uint VertexIdx : SV_VertexID) : SV_Position
{
    return mul(PerObjectBuffer.WorldViewProjection, float4(VertexPositions[VertexIdx], 1.f));
}

// 0 is what the target is cleared to: no mesh.
uint EntityIdPS() : SV_Target0
{
    return PerObjectBuffer.EntityId + 1;
}
