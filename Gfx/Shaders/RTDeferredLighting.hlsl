#include "Prelude.hlsli"
#include "SceneLights.hlsli"
#include "GBuffersCommon.hlsli"
#include "Common.hlsli"

ConstantBuffer<interop::RTDeferredLightingConstants> Constants : register(b0);

struct RTPayload
{
    uint Occluded;
};

[ALM_SHADER_TYPE("raygeneration")]
[shader("raygeneration")]
void RayGenMain()
{
    ConstantBuffer<interop::SceneConstants> SceneConstants = ResourceDescriptorHeap[Constants.SceneConstantsDI];
    RaytracingAccelerationStructure TLAS = ResourceDescriptorHeap[Constants.TLAS_DI];
    RWTexture2D<float4> OutputTex = ResourceDescriptorHeap[Constants.OutputTexDI];
    Texture2D SceneDepthTex = ResourceDescriptorHeap[Constants.SceneDepthDI];
    Texture2D GBuffer0 = ResourceDescriptorHeap[Constants.GBuffer0DI];
    Texture2D GBuffer1 = ResourceDescriptorHeap[Constants.GBuffer1DI];
    Texture2D GBuffer2 = ResourceDescriptorHeap[Constants.GBuffer2DI];
    Texture2D GBuffer3 = ResourceDescriptorHeap[Constants.GBuffer3DI];
        
    uint2 pixel = DispatchRaysIndex().xy;
    float2 uv = (pixel + 0.5) / DispatchRaysDimensions().xy;
    float2 ndc = uv * 2.0f - 1.0f;
    float4 farPoint = mul(SceneConstants.InvCamViewProjMatrix, float4(ndc.x, -ndc.y, 1, 1));
    float3 direction = normalize(farPoint.xyz / farPoint.w - SceneConstants.CamWorldPos);
    
    // --- Sky early exit
    
    float depth = SceneDepthTex.SampleLevel(pointClampSampler, uv, 0).r;
    if (depth == 0.0)
    {
        OutputTex[pixel] = 0;
        return;
    }
    float4 surfacePosView = PosReconstruction(uv, depth, SceneConstants.InvCamProjMatrix);
    
    // --- Decode G-Buffers
    
    float4 gbuffers[4];
    gbuffers[0] = GBuffer0.SampleLevel(pointClampSampler, uv, 0);
    gbuffers[1] = GBuffer1.SampleLevel(pointClampSampler, uv, 0);
    gbuffers[2] = GBuffer2.SampleLevel(pointClampSampler, uv, 0);
    gbuffers[3] = GBuffer3.SampleLevel(pointClampSampler, uv, 0);        
    MaterialSample surfaceMat = DecodeGBuffers(gbuffers);
    
    // --- AO + clouds
    
    float ambientOcclusion = SampleAmbientOcclusion(Constants.SSAO_DI, uv, surfaceMat.occlusion);
    float cloudsShadowFactor = SampleCloudsShadow(Constants.CloudsShadowmapDI, surfacePosView.xyz, SceneConstants);
    
    // --- Shadow ray
    
    float rtVisibility = 1.0;
    if(SceneConstants.MainDirLightEnabled != 0)
    {
        float3 worldPos = mul(SceneConstants.InvCamViewMatrix, float4(surfacePosView.xyz, 1)).xyz;
        float3 worldNormal = normalize(mul((float3x3) SceneConstants.InvCamViewMatrix, surfaceMat.normal));
        float3 sunDirWorld = normalize(mul((float3x3)SceneConstants.InvCamViewMatrix, SceneConstants.MainDirLight.viewSpaceDirection));
        
        float distToCam = distance(worldPos, SceneConstants.CamWorldPos);
        float shadowBias = SMALL_FLOAT + 0.002f * distToCam;
        
        RayDesc ray;
        ray.Origin = worldPos + worldNormal * shadowBias;
        ray.Direction = -sunDirWorld;
        ray.TMin = SMALL_FLOAT;
        ray.TMax = INFINITE_DEPTH;
        
        RTPayload payload;
        payload.Occluded = 1;
        
        TraceRay(
            TLAS,           // Acceleration Structure
            RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, // Flags
            0xff,           // InstanceInclusionMask
            0,              // RayContributionToHitGroupIndex
            0,              // MultiplierForGeometryContributionToHitGroupIndex
            0,              // MissShaderIndex
            ray,            // Ray
            payload);       // Payload
        
        rtVisibility = payload.Occluded ? 0.0 : 1.0;
    }

    // --- Shade
    
    float3 diffuse, specular;
    ShadeSurfaceSceneLights(
        SceneConstants,
        surfaceMat,
        surfacePosView.xyz,
        rtVisibility * cloudsShadowFactor,
        ambientOcclusion,
        diffuse,
        specular);
        
    float3 color = diffuse + specular + surfaceMat.emissiveColor;
    color = ApplyExposure(color, SceneConstants.ExposureFactorTextureDI);
    color = ClampFP16(color); // FP16 max guard

    OutputTex[pixel] = float4(color, 1.0);
}

[ALM_SHADER_TYPE("miss")]
[shader("miss")]
void MissMain(inout RTPayload payload)
{
    payload.Occluded = 0;
}
