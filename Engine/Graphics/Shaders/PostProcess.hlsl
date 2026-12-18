// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common.hlsli"

struct ShaderConstants
{
    uint GPassMainBufferIndex;
    uint GPassDepthBufferIndex;
};

ConstantBuffer<GlobalShaderData>    GlobalData          : register(b0, space0);
ConstantBuffer<ShaderConstants>     ShaderParams        : register(b1, space0);

SamplerState                        PointSampler        : register(s0, space0);
SamplerState                        LinearSampler       : register(s1, space0);

float4 PostProcessPS(in noperspective float4 Position : SV_Position,
                     in noperspective float2 UV : TEXCOORD) : SV_Target0
{
    Texture2D gpassDepth = ResourceDescriptorHeap[ShaderParams.GPassDepthBufferIndex];
    float depth = gpassDepth[Position.xy].r;

    if (depth > 0.f || GlobalData.AmbientLight.Intensity < 0.0001f)
    {
        Texture2D gpassMain = ResourceDescriptorHeap[ShaderParams.GPassMainBufferIndex];
        return gpassMain[Position.xy];
    }
    else
    {
        float4 clip = float4(2.f * UV.x - 1.f, -2.f * UV.y + 1.f, 0, 1.0f);
        float3 view = mul(GlobalData.InvProjection, clip).xyz;
        float3 direction = mul(view, (float3x3)GlobalData.View);

        return TextureCube(ResourceDescriptorHeap[GlobalData.AmbientLight.SpecularSrvIndex])
                    .SampleLevel(LinearSampler, direction, 0.1f) * GlobalData.AmbientLight.Intensity;
    }
}
