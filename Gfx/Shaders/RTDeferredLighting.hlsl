#include "Prelude.hlsli"
#include "SceneLights.hlsli"
#include "GBuffersCommon.hlsli"
#include "Common.hlsli"

ConstantBuffer<interop::RTDeferredLightingConstants> Constants : register(b0);

struct RTPayload
{
    uint Miss;
};

[ALM_SHADER_TYPE("raygeneration")]
[shader("raygeneration")]
void RayGenMain()
{
    ConstantBuffer<interop::SceneConstants> SceneConstants = ResourceDescriptorHeap[Constants.sceneDI];
    RaytracingAccelerationStructure TLAS = ResourceDescriptorHeap[Constants.TLAS_DI];
    RWTexture2D<float4> OutputTex = ResourceDescriptorHeap[Constants.OutputTexDI];
        
    uint2 pixel = DispatchRaysIndex().xy;
    float2 ndc = ((pixel + 0.5f) / DispatchRaysDimensions().xy) * 2.0f - 1.0f;
    float4 farPoint = mul(SceneConstants.InvCamViewProjMatrix, float4(ndc.x, -ndc.y, 1, 1));
    float3 direction = normalize(farPoint.xyz / farPoint.w - SceneConstants.CamWorldPos);
    
    RayDesc ray;
    ray.Origin = SceneConstants.CamWorldPos;
    ray.Direction = direction;
    ray.TMin = SMALL_FLOAT;
    ray.TMax = INFINITE_DEPTH;
    
    RTPayload payload;
    payload.Miss = 0;
    
    TraceRay(
        TLAS,           // Acceleration Structure
        RAY_FLAG_NONE,  // Flags
        0xff,           // InstanceInclusionMask
        0,              // RayContributionToHitGroupIndex
        0,              // MultiplierForGeometryContributionToHitGroupIndex
        0,              // MissShaderIndex
        ray,            // Ray
        payload);       // Payload

    float3 color = payload.Miss ? float3(0.05, 0.05, 0.08) : float3(1, 0.2, 0.1); // miss=dark, hit=red
    OutputTex[pixel] = float4(color, 1.0);
}

[ALM_SHADER_TYPE("miss")]
[shader("miss")]
void MissMain(inout RTPayload payload)
{
    payload.Miss = 1;
}
