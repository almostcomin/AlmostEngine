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
    else if (Constants.colorSpace == COLOR_SPACE_HDR10_ST2084)
    {
        // https://github.com/microsoft/DirectX-Graphics-Samples/blob/master/Samples/Desktop/D3D12HDR/src/presentPS.hlsl
        const float st2084max = 10000.0;
        // Paper white scales the scene, but the UI stays anchored to the fixed SDR reference white (BT.2408),
        // so menu brightness does not follow the paper white setting
        const float uiReferenceWhiteNits = 203.0f;
        const float3 nits = lerp(sceneColor.rgb * Constants.paperWhiteNits, uiColor.rgb * uiReferenceWhiteNits, uiColor.a);
	    // The input is in Rec.709, but the display is Rec.2020
        color.rgb = Rec709ToRec2020(nits / st2084max);
        // Apply the ST.2084 curve to the result.
        color.rgb = LinearToST2084(color.rgb);
    }
    else // colorSpace == COLOR_SPACE_HDR_LINEAR
    {
        // Just pass through
    }
        
    return color;
}