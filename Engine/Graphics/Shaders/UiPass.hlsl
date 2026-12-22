// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common.hlsli"

// The UI pass (graphics::UiDrawData): textured, vertex-coloured triangles over the surface's target, one draw per
// command. The vertices and the 16-bit indices are read from buffers (no input layout, no index buffer binding).

ConstantBuffer<UiPassConstants> UiParams      : register(b0, space0);
StructuredBuffer<UiVertex>      UiVertices    : register(t0, space0);
ByteAddressBuffer               UiIndices     : register(t1, space0);
SamplerState                    LinearSampler : register(s0, space0);

struct UiVSOutput
{
    float4 Position : SV_Position;
    float4 Color    : COLOR;
    float2 UV       : TEXCOORD;
};

float3 SrgbToLinear(float3 c)
{
    return select(c <= 0.04045f, c / 12.92f, pow((c + 0.055f) / 1.055f, 2.4f));
}

float4 UnpackColor(uint c)
{
    return float4(c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff, c >> 24) / 255.f;
}

UiVSOutput UiPassVS(in uint VertexIdx : SV_VertexID)
{
    const uint i = UiParams.IndexOffset + VertexIdx;
    // The 16-bit indices are read in 4-byte words.
    const uint word = UiIndices.Load((i * 2) & ~3u);
    const uint index = (i & 1) ? (word >> 16) : (word & 0xffff);
    const UiVertex v = UiVertices[UiParams.VertexOffset + index];

    UiVSOutput output;
    output.Position = float4(v.Position * UiParams.Scale + UiParams.Translate, 0.f, 1.f);
    const float4 color = UnpackColor(v.Color);
    output.Color = float4(SrgbToLinear(color.rgb), color.a);
    output.UV = v.UV;
    return output;
}

float4 UiPassPS(in UiVSOutput input) : SV_Target0
{
    const Texture2D<float4> texture = Texture2D<float4>(ResourceDescriptorHeap[UiParams.TextureIndex]);
    return input.Color * texture.Sample(LinearSampler, input.UV);
}
