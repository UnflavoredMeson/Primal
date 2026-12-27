// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common.hlsli"

// A line around the pixels that EntityId.hlsl drew, over the surface's target. It is outside of the shape and gets
// softer at its outer edge.

ConstantBuffer<OutlineConstants> OutlineParams : register(b0, space0);

static const float OutlineWidth = 2.f; // pixels
static const int   OutlineReach = 2;

float4 OutlinePS(in noperspective float4 Position : SV_Position,
                 in noperspective float2 UV : TEXCOORD) : SV_Target0
{
    const Texture2D<uint> ids = ResourceDescriptorHeap[OutlineParams.IdTextureIndex];
    const int2 pixel = int2(Position.xy);
    if (ids[pixel] != 0)
    {
        return 0.f; // blended: nothing changes
    }

    float nearest = OutlineWidth + 1.f;
    for (int y = -OutlineReach; y <= OutlineReach; ++y)
    {
        for (int x = -OutlineReach; x <= OutlineReach; ++x)
        {
            const int2 neighbor = pixel + int2(x, y);
            // The texture can be larger than the surface, with an older picture beside it.
            const bool isInside = all(neighbor >= 0) && all(neighbor < int2(OutlineParams.SurfaceSize));
            if (isInside && ids[neighbor] != 0)
            {
                nearest = min(nearest, length(float2(x, y)));
            }
        }
    }

    const float coverage = saturate(OutlineWidth + 0.5f - nearest);
    return float4(OutlineParams.Color.rgb, OutlineParams.Color.a * coverage);
}
