#include "Prelude.hlsli"
#include "SceneLights.hlsli"
#include "GBuffersCommon.hlsli"
#include "Common.hlsli"
#include "RTSurfaceFetch.hlsli"

ConstantBuffer<interop::RTDeferredLightingConstants> Constants : register(b0);

struct RTPayload
{
    float3 WorldNormal;
    uint MaterialIndex;
    float3 Albedo;
    uint Missed;
    float RayT;
};

float3 ApplyBias(float3 pos, float3 normal, float3 camPos)
{
    float bias = SMALL_FLOAT + 0.002 * distance(pos, camPos);
    return pos + normal * bias;
}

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
    StructuredBuffer<interop::MaterialData> MaterialsBuffer = ResourceDescriptorHeap[SceneConstants.MaterialsBufferDI];
        
    const uint2 pixel = DispatchRaysIndex().xy;
    const float2 uv = (pixel + 0.5) / DispatchRaysDimensions().xy;
    
    // Sky early exit    
    const float depth = SceneDepthTex.SampleLevel(pointClampSampler, uv, 0).r;
    if (depth == 0.0)
    {
        OutputTex[pixel] = 0;
        return;
    }
    
    // Decode G-Buffers
    float4 gbuffers[4];
    gbuffers[0] = GBuffer0.SampleLevel(pointClampSampler, uv, 0);
    gbuffers[1] = GBuffer1.SampleLevel(pointClampSampler, uv, 0);
    gbuffers[2] = GBuffer2.SampleLevel(pointClampSampler, uv, 0);
    gbuffers[3] = GBuffer3.SampleLevel(pointClampSampler, uv, 0);
    MaterialSample surfaceMat = DecodeGBuffers(gbuffers);
    
    // Frame of the primary ray
    const float4 surfacePosView = PosReconstruction(uv, depth, SceneConstants.InvCamProjMatrix);
    const float3 worldPos = mul(SceneConstants.InvCamViewMatrix, float4(surfacePosView.xyz, 1)).xyz;
    const float3 worldNormal = normalize(mul((float3x3) SceneConstants.InvCamViewMatrix, surfaceMat.normal));
    const float3 sunDirWorld = normalize(mul((float3x3) SceneConstants.InvCamViewMatrix, SceneConstants.MainDirLight.viewSpaceDirection));

    // AO + clouds    
    const float ambientOcclusion = SampleAmbientOcclusion(Constants.SSAO_DI, uv, surfaceMat.occlusion);
    const float cloudsShadowFactor = SampleCloudsShadow(Constants.CloudsShadowmapDI, surfacePosView.xyz, SceneConstants);
    
    // --- Primary ray
    
    float rtVisibility = 1.0;
    if (SceneConstants.MainDirLightEnabled != 0)
    {
        RayDesc ray;
        ray.Origin = ApplyBias(worldPos, worldNormal, SceneConstants.CamWorldPos);
        ray.Direction = -sunDirWorld;
        ray.TMin = SMALL_FLOAT;
        ray.TMax = INFINITE_DEPTH;
        RTPayload payload = (RTPayload)0;
        TraceRay(TLAS, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER,
                 0xff, 0, 0, 0, ray, payload);
        rtVisibility = payload.Missed ? 1.0 : 0.0;   // (antes: Occluded ? 0.0 : 1.0)
    }
    
    float3 diffuse, specular;
    ShadeSurfaceSceneLights(
        SceneConstants,
        surfaceMat,
        surfacePosView.xyz,
        rtVisibility * cloudsShadowFactor,
        ambientOcclusion,
        diffuse,
        specular);
    
    // --- Bounce GI
    
    RayDesc giRay;
    giRay.Origin = ApplyBias(worldPos, worldNormal, SceneConstants.CamWorldPos);
    giRay.Direction = worldNormal;
    giRay.TMin = SMALL_FLOAT;
    giRay.TMax = INFINITE_DEPTH;
    
    RTPayload giPayload = (RTPayload)0;
    giPayload.Missed = 1; // defensive: a hit whose shaders never ran degrades to ambient
    TraceRay(
        TLAS,
        0,          // no ray flags: per-geometry opaque flags govern
        0xff,       // InstanceInclusionMask
        0,          // RayContributionToHitGroupIndex
        0,          // MultiplierForGeometryContributionToHitGroupIndex
        0,          // MissShaderIndex
        giRay,      // Ray
        giPayload); // Payload
    
    float3 indirect = float3(0, 0, 0);
    if (giPayload.Missed == 0)
    {
        // Hit: view-space reconstruction
        float3 hitWorldPos = giRay.Origin + giRay.Direction * giPayload.RayT;
        float3 hitPosView = mul(SceneConstants.CamViewMatrix, float4(hitWorldPos, 1)).xyz;
        float3 hitNormalView = normalize(mul((float3x3)SceneConstants.CamViewMatrix, giPayload.WorldNormal));
        
        // MaterialSample (v1: secondary surefaces only)
        MaterialSample bounceMat = DefaultMaterialSample();
        bounceMat.diffuseAlbedo = giPayload.Albedo;
        bounceMat.normal = hitNormalView;
        bounceMat.roughness = 1.0; // no specular
        bounceMat.specularF0 = 0.0;
        bounceMat.occlusion = 1.0;
        bounceMat.emissiveColor = MaterialsBuffer[giPayload.MaterialIndex].emissiveColor; // TODO: Sample texture
        
        // Shadow ray
        float bounceVisibility = 1.0;
        if (SceneConstants.MainDirLightEnabled != 0)
        {
            RayDesc shadowRay;
            shadowRay.Origin = ApplyBias(hitWorldPos, giPayload.WorldNormal, SceneConstants.CamWorldPos);
            shadowRay.Direction = -sunDirWorld;
            shadowRay.TMin = SMALL_FLOAT;
            shadowRay.TMax = INFINITE_DEPTH;

            RTPayload shadowPayload = (RTPayload)0;
            TraceRay(
                TLAS,           // Acceleration Structure
                RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER,
                0xff,           // InstanceInclusionMask
                0,              // RayContributionToHitGroupIndex
                0,              // MultiplierForGeometryContributionToHitGroupIndex
                0,              // MissShaderIndex
                shadowRay,      // Ray
                shadowPayload); // Payload
            
            bounceVisibility = shadowPayload.Missed ? 1.0 : 0.0;
        }

        const float cloudsBounceShadowFactor =
            SampleCloudsShadow(Constants.CloudsShadowmapDI, hitPosView, SceneConstants);
        
        float3 bounceDiffuse, bounceSpecular; // especular discarded (v1)
        ShadeSurfaceSceneLights(
            SceneConstants,
            bounceMat,
            hitPosView,
            bounceVisibility * cloudsBounceShadowFactor,
            1.0, // No AO
            bounceDiffuse,
            bounceSpecular);
        
        indirect = bounceDiffuse;
    }
    else
    {
        // Miss -> Ambient
        indirect = lerp(SceneConstants.AmbientBottom.rgb, SceneConstants.AmbientTop.rgb, giRay.Direction.y * 0.5 + 0.5);
    }
    
    float3 color = diffuse + specular + surfaceMat.emissiveColor + indirect;
    
    color = ApplyExposure(color, SceneConstants.ExposureFactorTextureDI);
    color = ClampFP16(color); // FP16 max guard
    OutputTex[pixel] = float4(color, 1.0);
}

[ALM_SHADER_TYPE("miss")]
[shader("miss")]

void MissMain(inout RTPayload payload)
{
    payload.Missed = 1;
}

[ALM_SHADER_TYPE("closesthit")]
[shader("closesthit")]

void ClosestHitMain(inout RTPayload payload, in BuiltInTriangleIntersectionAttributes attrs)
{
    ConstantBuffer<interop::SceneConstants> SceneConstants = ResourceDescriptorHeap[Constants.SceneConstantsDI];
    StructuredBuffer<interop::InstanceData> InstancesDataBuffer = ResourceDescriptorHeap[SceneConstants.InstanceBufferDI];
    StructuredBuffer<interop::MeshData> MeshesDataBuffer = ResourceDescriptorHeap[SceneConstants.MeshesBufferDI];
    StructuredBuffer<interop::MaterialData> MaterialsBuffer = ResourceDescriptorHeap[SceneConstants.MaterialsBufferDI];
    
    interop::InstanceData instanceData = InstancesDataBuffer[InstanceID()];
    HitSurfaceInfo surface = FetchHitSurface(instanceData, MeshesDataBuffer, PrimitiveIndex(), attrs.barycentrics);
    
    const bool isFrontFace = (HitKind() == HIT_KIND_TRIANGLE_FRONT_FACE);

    interop::MaterialData matData = MaterialsBuffer[instanceData.MaterialIndex];
    MaterialTextureSample texturesSample = SampleMaterialTexturesLOD(surface.UV, matData, 0);
    MaterialSample matSample = EvaluateSceneMaterial(surface.WorldNormal, surface.WorldTangent, matData, texturesSample, isFrontFace);

    payload.Missed = 0;
    payload.WorldNormal = matSample.normal;
    payload.Albedo = matSample.diffuseAlbedo;
    payload.MaterialIndex = instanceData.MaterialIndex;
    payload.RayT = RayTCurrent();
}
