#include "Prelude.hlsli"
#include "GBuffersCommon.hlsli"
#include "Common.hlsli"
#include "SceneLights.hlsli"

// Shadow occlusion source: exactly one is active per lighting path.
ALM_REQUIRE_VARIANT(RT_SHADOW, SHADOWMAP)

[ALM_SHADER_TYPE("pixel")]

// Keep in sync with alm::gfx::DebugMaterialChannel
static const uint Channel_Disabled          = 0;
static const uint Channel_BaseColor         = 1;
static const uint Channel_Metalness         = 2;
static const uint Channel_Anisotropy        = 3;
static const uint Channel_Roughness         = 4;
static const uint Channel_Scattering        = 5;
static const uint Channel_Translucency      = 6;
static const uint Channel_NormalMap         = 7;
static const uint Channel_OcclusionMap      = 8;
static const uint Channel_Emissive          = 9;
static const uint Channel_SpecularF0        = 10;
static const uint Channel_AmbientOcclusion  = 11;
static const uint Channel_ShadowOcclusion   = 12;

struct RTPayload
{
    uint Occluded;
};

ConstantBuffer<interop::MaterialChannelDebugConstants> Constants : register(b0);
struct PS_INPUT
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[RootSignature(BindlessRootSignature)]
float4 main(PS_INPUT input) : SV_Target
{
    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[Constants.SceneConstantsDI];
    Texture2D sceneDepth = ResourceDescriptorHeap[Constants.SceneDepthDI];
    Texture2D GBuffer0 = ResourceDescriptorHeap[Constants.GBuffer0DI];
    Texture2D GBuffer1 = ResourceDescriptorHeap[Constants.GBuffer1DI];
    Texture2D GBuffer2 = ResourceDescriptorHeap[Constants.GBuffer2DI];
    Texture2D GBuffer3 = ResourceDescriptorHeap[Constants.GBuffer3DI];

    float depth = sceneDepth.SampleLevel(pointClampSampler, input.uv, 0).r;
    float4 gbuffers[4];
    gbuffers[0] = GBuffer0.SampleLevel(pointClampSampler, input.uv, 0);
    gbuffers[1] = GBuffer1.SampleLevel(pointClampSampler, input.uv, 0);
    gbuffers[2] = GBuffer2.SampleLevel(pointClampSampler, input.uv, 0);
    gbuffers[3] = GBuffer3.SampleLevel(pointClampSampler, input.uv, 0);

    MaterialSample surfaceMat = DecodeGBuffers(gbuffers);
    float4 surfacePosView = PosReconstruction(input.uv, depth, sceneData.InvCamProjMatrix);

    float3 color = 0.0;
    if (Constants.MaterialChannel == Channel_BaseColor)
    {
        color = surfaceMat.diffuseAlbedo;
    }
    else if (Constants.MaterialChannel == Channel_Metalness)
    {
        color = surfaceMat.metalness;
    }
    else if (Constants.MaterialChannel == Channel_Anisotropy)
    {
        color = 1.f; // TODO
    }
    else if (Constants.MaterialChannel == Channel_Roughness)
    {
        color = surfaceMat.roughness;
    }
    else if (Constants.MaterialChannel == Channel_Scattering)
    {
        color = 1.f; // TODO
    }
    else if (Constants.MaterialChannel == Channel_Translucency)
    {
        color = surfaceMat.opacity;
    }
    else if (Constants.MaterialChannel == Channel_NormalMap)
    {
        color = mul((float3x3)sceneData.InvCamViewMatrix, surfaceMat.normal) * 0.5 + 0.5;
    }
    else if (Constants.MaterialChannel == Channel_OcclusionMap)
    {
        color = surfaceMat.occlusion;
    }
    else if (Constants.MaterialChannel == Channel_Emissive)
    {
        color = surfaceMat.emissiveColor;
    }
    else if (Constants.MaterialChannel == Channel_SpecularF0)
    {
        color = surfaceMat.specularF0;
    }
    else if (Constants.MaterialChannel == Channel_AmbientOcclusion)
    {
        color = 1.0;
        if (Constants.SSAO_DI != INVALID_DESCRIPTOR_INDEX)
        {
            Texture2D SSAOTex = ResourceDescriptorHeap[Constants.SSAO_DI];
            color = abs(SSAOTex.SampleLevel(pointClampSampler, input.uv, 0).r);
        }
    }
    else if (Constants.MaterialChannel == Channel_ShadowOcclusion)
    {
#if RT_SHADOW
        // Raw occlusion via inline ray tracing (the same rays the RT lighting casts)
        RaytracingAccelerationStructure TLAS = ResourceDescriptorHeap[Constants.TLAS_DI];

        float3 worldPos = mul(sceneData.InvCamViewMatrix, float4(surfacePosView.xyz, 1)).xyz;
        float3 sunDirWorld = normalize(mul((float3x3)sceneData.InvCamViewMatrix, sceneData.MainDirLight.viewSpaceDirection));
        float3 worldNormal = normalize(mul((float3x3)sceneData.InvCamViewMatrix, surfaceMat.normal));

        // Normal-offset bias, same recipe as the RT lighting stage
        float distToCam = distance(worldPos, sceneData.CamWorldPos);
        float shadowBias = 0.01f + 0.002f * distToCam;

        RayDesc ray;
        ray.Origin = worldPos + worldNormal * shadowBias;
        ray.Direction = -sunDirWorld;
        ray.TMin = SMALL_FLOAT;
        ray.TMax = INFINITE_DEPTH;

        RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> rayQuery;
        rayQuery.TraceRayInline(TLAS, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, 0xff, ray);
        rayQuery.Proceed();

        bool occluded = rayQuery.CommittedStatus() != COMMITTED_NOTHING;
        color = occluded ? 0.0 : 1.0;
#elif SHADOWMAP
        // The truthful raster shadow: the shadowmap PCF the raster lighting samples
        float shadowFactor = SampleMainDirLightShadowmap(
            Constants.ShadowmapDI, Constants.oneOverShadowmapResolution, surfacePosView, sceneData);
        color = shadowFactor.xxx;
#endif
    }

    color = ClampFP16(color); // FP16 max guard

    return float4(color, 1.0);
}
