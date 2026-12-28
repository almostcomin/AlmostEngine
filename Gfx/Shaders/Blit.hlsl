#include "Prelude.hlsli"

[ALM_SHADER_TYPE("vertex")]

struct VS_OUTPUT
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[RootSignature(BindlessRootSignature)]
VS_OUTPUT main(uint vertexID : SV_VertexID)
{
    VS_OUTPUT o;

    // Fullscreen triangle (no VB)
    float2 pos;
    pos.x = (vertexID == 2) ? 3.0f : -1.0f;
    pos.y = (vertexID == 1) ? -3.0f : 1.0f;

    o.position = float4(pos, 0.0, 1.0);
    o.uv = float2((pos.x + 1.0) * 0.5, (1.0f - pos.y) * 0.5);

    return o;
}

[ALM_SHADER_TYPE("pixel")]

ConstantBuffer<interop::BlitGraphicsConstants> Constants : register(b0);

struct PS_INPUT
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[RootSignature(BindlessRootSignature)]
float4 main(PS_INPUT input) : SV_Target
{
    Texture2D texture = ResourceDescriptorHeap[Constants.textureDI];

    float4 color = texture.Sample(linearClampSampler, input.uv);

    return color;
}

[ALM_SHADER_TYPE("compute")]

ConstantBuffer<interop::BlitComputeConstants> Constants : register(b0);

[RootSignature(BindlessRootSignature)]
[numthreads(16, 16, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    Texture2D<float4> srcTexture = ResourceDescriptorHeap[Constants.srcTextureDI];
    RWTexture2D<float4> dstTexture = ResourceDescriptorHeap[Constants.dstTextureDI];

    uint2 pixelPos = DTid.xy + Constants.viewBegin.xy;
    if (all(pixelPos.xy < Constants.viewEnd.xy))
    {
        float4 color = srcTexture[pixelPos];
        dstTexture[pixelPos] = color;
    }
}
