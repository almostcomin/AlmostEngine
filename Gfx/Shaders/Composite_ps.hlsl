#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"
#include "Color.hlsli"

// These values must match the st::rhi::ColorSpace enum
#define COLOR_SPACE_SRGB            0
#define COLOR_SPACE_HDR10_ST2084    1
#define COLOR_SPACE_HDR_LINEAR      2

ConstantBuffer<interop::CompositeConstants> Constants : register(b0);

struct PS_INPUT
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[RootSignature(BindlessRootSignature)]
float4 main(PS_INPUT input) : SV_Target
{
    Texture2D sceneTexture = ResourceDescriptorHeap[Constants.sceneTextureDI];
    
    // Remap the backbuffer UV into and show black outside it (the UI is composited on top)
    float2 sceneUV = (input.uv - Constants.viewportOrigin) / Constants.viewportSize;
    float4 sceneColor = float4(0.0, 0.0, 0.0, 1.0);
    if (all(sceneUV >= 0.0) && all(sceneUV <= 1.0))
    {
        sceneColor = sceneTexture.Sample(pointClampSampler, sceneUV);
    }
        
    Texture2D uiTexture = ResourceDescriptorHeap[Constants.uiTextureDI];
    float4 uiColor = uiTexture.Sample(pointClampSampler, input.uv);
    
    uiColor.rgb = SRGBToLinear(uiColor.rgb);
    float4 color = float4(lerp(sceneColor.rgb, uiColor.rgb, uiColor.a), 1.0);
    
    if (Constants.colorSpace == COLOR_SPACE_SRGB)
    {
        // assuming back-buffer is SRGB, do not LinearToSRGB
    }
    else
    {
        // The tone mapper outputs display-linear values normalized to the fixed 203 nits
        // reference white (BT.2408), in Rec.2020 primaries for both HDR paths
        const float referenceWhiteNits = 203.0f;
        const float3 uiNits = uiColor.rgb * referenceWhiteNits;

        if (Constants.colorSpace == COLOR_SPACE_HDR10_ST2084)
        {
            // Blend the scene (already Rec.2020) with the UI (Rec.709) in nits, then PQ encode
            const float3 nits = lerp(sceneColor.rgb * referenceWhiteNits, Rec709ToRec2020(uiNits), uiColor.a);
            color.rgb = LinearToST2084(nits / 10000.0);
        }
        else // COLOR_SPACE_HDR_LINEAR: scRGB backbuffer is Rec.709 linear with 1.0 = 80 nits
        {
            const float3 nits = lerp(Rec2020ToRec709(sceneColor.rgb) * referenceWhiteNits, uiNits, uiColor.a);
            color.rgb = nits / 80.0;
        }
    }
        
    return color;
}