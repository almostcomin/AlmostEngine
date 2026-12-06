#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"
#include "Common.hlsli"

float3 HDRHighlightRolloff(float3 x, float knee, float max)
{
    float3 result;
    result.r = x.r < knee ? x.r : knee + (x.r - knee) / (1.0 + (x.r - knee) / (max - knee));
    result.g = x.g < knee ? x.g : knee + (x.g - knee) / (1.0 + (x.g - knee) / (max - knee));
    result.b = x.b < knee ? x.b : knee + (x.b - knee) / (1.0 + (x.b - knee) / (max - knee));
    return result;
}

ConstantBuffer<interop::TonemapConstants> Constants : register(b0);

[RootSignature(BindlessRootSignature)]
[numthreads(16, 16, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    Texture2D<float4> inputTexture = ResourceDescriptorHeap[Constants.InputColorTextureDI];
    Texture2D<float> exposureRatioTexture = ResourceDescriptorHeap[Constants.InputExposureRatioTextureDI];
    RWTexture2D<float4> outputTexture = ResourceDescriptorHeap[Constants.OutputTextureDI];
    
    if (any(DTid.xy >= Constants.TextureDims))
        return;
    
    float4 color = inputTexture[DTid.xy];
    color.rgb *= exposureRatioTexture[uint2(0, 0)];
    color.rgb = ClampFP16(color.rgb); // FP16 max guard
    color.rgb = max(color.rgb, 0.0);
    
    color.rgb = HDRHighlightRolloff(color.rgb, Constants.HighlightKnee, Constants.HighlightMax);
        
    outputTexture[DTid.xy] = color;
}