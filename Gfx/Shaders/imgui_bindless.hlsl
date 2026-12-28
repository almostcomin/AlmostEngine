#include "Prelude.hlsli"
#include "Interop/ImGUI_CB.h"

[ALM_SHADER_TYPE("vertex")]

ConstantBuffer<interop::ImGUI_CB> CB : register(b0);

struct PS_INPUT
{
    float4 out_pos : SV_POSITION;
    float4 out_col : COLOR0;
    float2 out_uv  : TEXCOORD0;
};

struct ImDrawVert
{
    float2 pos;
    float2 uv;
    uint color; // RGBA8 packed
};

float4 UnpackColor(uint v)
{
    return float4(
        (v & 0xFF) / 255.0,
        ((v >> 8) & 0xFF) / 255.0,
        ((v >> 16) & 0xFF) / 255.0,
        ((v >> 24) & 0xFF) / 255.0);
};

[RootSignature(BindlessRootSignature)]
PS_INPUT main(uint vertexID : SV_VertexID)
{
    StructuredBuffer<uint16_t> indexBuffer = ResourceDescriptorHeap[CB.indexBuffer];
    StructuredBuffer<ImDrawVert> vertexBuffer = ResourceDescriptorHeap[CB.vertexBuffer];

    PS_INPUT output;

    uint idxOffset = CB.indexOffset;
    uint baseIndex = indexBuffer[vertexID + idxOffset];

    uint vertexOffset = CB.vertexBufferOffset;
    ImDrawVert v = vertexBuffer[baseIndex + vertexOffset];

    // Transform to NDC
    output.out_pos.xy = (v.pos.xy - CB.clipOffset) * CB.invDisplaySize * float2(2.0, -2.0) + float2(-1.0, 1.0);
    output.out_pos.zw = float2(0, 1);

    output.out_col = UnpackColor(v.color);
    output.out_uv = v.uv;

    return output;
}

[ALM_SHADER_TYPE("pixel")]

using ImGuiTexFlags = uint;
static const ImGuiTexFlags ImGuiTexFlags_None               = 0;
static const ImGuiTexFlags ImGuiTexFlags_IgnoreAlpha        = 1 << 0;
static const ImGuiTexFlags ImGuiTexFlags_HideRedChannel     = 1 << 1;
static const ImGuiTexFlags ImGuiTexFlags_HideGreenChannel   = 1 << 2;
static const ImGuiTexFlags ImGuiTexFlags_HideBlueChannel    = 1 << 3;
static const ImGuiTexFlags ImGuiTexFlags_ShowAlphaChannel   = 1 << 4;

ConstantBuffer<interop::ImGUI_CB> CB : register(b0);

struct PS_INPUT
{
    float4 pos : SV_POSITION;
    float4 col : COLOR0;
    float2 uv  : TEXCOORD0;
};

[RootSignature(BindlessRootSignature)]
float4 main(PS_INPUT input) : SV_Target
{
    if (CB.textureIndex == INVALID_DESCRIPTOR_INDEX)
        return float4(0.0, 0.0, 0.0, 1.0);

    float4 src_col;
    if (CB.bool_IsArrayTexture == 1)
    {
        Texture2DArray texture = ResourceDescriptorHeap[CB.textureIndex];
        src_col = input.col * texture.SampleLevel(pointWrapSampler, float3(input.uv, CB.slice), CB.mip);
    }
    else if (CB.bool_Is3DTexture == 1)
    {
        Texture3D texture = ResourceDescriptorHeap[CB.textureIndex];
        src_col = input.col * texture.SampleLevel(pointWrapSampler, float3(input.uv, CB.slice), CB.mip);
    }
    else
    {
        Texture2D texture = ResourceDescriptorHeap[CB.textureIndex];
        src_col = input.col * texture.SampleLevel(pointWrapSampler, input.uv, CB.mip);
    }

    float4 out_col = src_col;

    if (CB.flags & ImGuiTexFlags_IgnoreAlpha)
        out_col.a = 1.0;

    if (CB.flags & ImGuiTexFlags_HideRedChannel)
        out_col.r = 0.0;

    if (CB.flags & ImGuiTexFlags_HideGreenChannel)
        out_col.g = 0.0;

    if (CB.flags & ImGuiTexFlags_HideBlueChannel)
        out_col.b = 0.0;

    if (CB.flags & ImGuiTexFlags_ShowAlphaChannel)
        out_col.rgb = src_col.aaa;

    return out_col;
}
