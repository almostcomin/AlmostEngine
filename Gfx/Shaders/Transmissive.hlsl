#include "Prelude.hlsli"
#include "Common.hlsli"

[ALM_SHADER_TYPE("vertex")]

ALM_REQUIRE_VARIANT(GPU_CULL)
ALM_REQUIRE_SM(6.8; GPU_CULL)

ConstantBuffer<interop::TransmissiveStageConstants> StageConstants : register(b0);
ConstantBuffer<interop::MeshPassProcessorConstants> DrawConstants : register(b1);

struct VS_OUTPUT
{
    float4 pos : SV_POSITION;
    float3 normal : NORMAL;
    float4 tangent : TANGENT; // xyz = tangent, w = handedness (-1 or +1)
    float2 uv : TEXCOORD0;
    float3 posView : TEXCOORD1;
    nointerpolation uint materialIndex : MATERIAL;
};

[RootSignature(BindlessRootSignature)]
VS_OUTPUT main(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID
#if GPU_CULL
    , uint startInstance : SV_StartInstanceLocation
#endif
)
{
    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[StageConstants.sceneDI];
    StructuredBuffer<interop::InstanceTransformData> instancesTransformDataBuffer = ResourceDescriptorHeap[sceneData.InstanceBufferDI];
    StructuredBuffer<interop::MeshData> meshesDataBuffer = ResourceDescriptorHeap[sceneData.MeshesBufferDI];

    VS_OUTPUT output;

#if GPU_CULL
    StructuredBuffer<interop::InstancePayload> payloadBuffer = ResourceDescriptorHeap[StageConstants.payloadDI];

    interop::InstancePayload vp = payloadBuffer[startInstance + instanceID];
    interop::InstanceTransformData instanceTransformData = instancesTransformDataBuffer[vp.InstanceIndex];
    interop::MeshData meshData = meshesDataBuffer[vp.MeshIndex];
    output.materialIndex = vp.MaterialIndex;
#else
    ByteAddressBuffer instancesIndexBuffer = ResourceDescriptorHeap[StageConstants.instancesDI];

    uint actualInstanceId = instanceID + DrawConstants.baseInstanceIdx;
    uint instanceIndex = instancesIndexBuffer.Load(actualInstanceId * 4);
    interop::InstanceTransformData instanceTransformData = instancesTransformDataBuffer[instanceIndex];
    interop::MeshData meshData = meshesDataBuffer[DrawConstants.meshIndex];
    output.materialIndex = DrawConstants.materialIndex;
#endif

    ByteAddressBuffer indexBuffer = ResourceDescriptorHeap[meshData.indexBufferDI];
    ByteAddressBuffer vertexBuffer = ResourceDescriptorHeap[meshData.vertexBufferDI];

    // Fetch vertex data
    uint baseIndex = GetIndex(indexBuffer, meshData.indexOffsetBytes, meshData.indexSize, vertexID);
    uint vertexBufferOffset = meshData.vertexBufferOffsetBytes + (baseIndex * meshData.vertexStride);

    float3 pos = LoadVertexAttributeFloat3(vertexBuffer, vertexBufferOffset, meshData.vertexPositionOffset);
    float3 normal = Unpack_RGB8_SNORM(LoadVertexAttributeUInt(vertexBuffer, vertexBufferOffset, meshData.vertexNormalOffset));
    float4 tangent = Unpack_RGBA8_SNORM(LoadVertexAttributeUInt(vertexBuffer, vertexBufferOffset, meshData.vertexTangetOffset));
    float2 uv0 = LoadVertexAttributeFloat2(vertexBuffer, vertexBufferOffset, meshData.vertexTexCoord0Offset);

    // Transform
    float4 posWorld = mul(instanceTransformData.modelMatrix, float4(pos, 1.0f));
    float3 posView = mul(sceneData.CamViewMatrix, posWorld).xyz;
    float4 posClip = mul(sceneData.CamViewProjMatrix, posWorld);

    // Normal
    const float3x3 normalMatrix = (float3x3) transpose(instanceTransformData.inverseModelMatrix);
    float3 normalWorld = normalize(mul(normalMatrix, normal));
    float3 normalView = normalize(mul((float3x3) sceneData.CamViewMatrix, normalWorld));

    // Tangent
    float3 tangentWorld = normalize(mul(instanceTransformData.modelMatrix, float4(tangent.xyz, 0.0)).xyz);
    float3 tangentView = normalize(mul((float3x3) sceneData.CamViewMatrix, tangentWorld));

    // Output

    output.pos = posClip;
    output.normal = normalView;
    output.tangent = float4(tangentView, tangent.w);
    output.uv = uv0;
    output.posView = posView;

    return output;
}

[ALM_SHADER_TYPE("pixel")]

#include "SceneLights.hlsli"

ConstantBuffer<interop::TransmissiveStageConstants> StageConstants : register(b0);

struct PS_INPUT
{
    float4 pos : SV_POSITION;
    float3 normal : NORMAL;
    float4 tangent : TANGENT; // xyz = tangent, w = handedness (-1 or +1)
    float2 uv : TEXCOORD0;
    float3 posView : TEXCOORD1;
    nointerpolation uint materialIndex : MATERIAL;
};

struct PS_OUTPUT
{
    float4 color : SV_Target0;
    float4 blendFactor : SV_Target1;
};

[RootSignature(BindlessRootSignature)]
PS_OUTPUT main(PS_INPUT input, bool isFrontFace : SV_IsFrontFace)
{
    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[StageConstants.sceneDI];
    StructuredBuffer<interop::MaterialData> materialsBuffer = ResourceDescriptorHeap[sceneData.MaterialsBufferDI];

    // Get surface material
    interop::MaterialData matData = materialsBuffer[input.materialIndex];
    MaterialTextureSample texturesSample = SampleMaterialTextures(input.uv, matData);
    MaterialSample surfaceMat = EvaluateSceneMaterial(input.normal, input.tangent, matData, texturesSample, isFrontFace);

    if ((matData.cullMode == interop::CULLMODE_BACK && !isFrontFace) ||
        (matData.cullMode == interop::CULLMODE_FRONT && isFrontFace))
    {
        discard;
    }

    if (matData.alphaMode == interop::ALPHAMODE_MASK)
    {
        clip(surfaceMat.opacity - matData.alphaCutoff);
    }

    // World pos reconstruction
    float4 surfacePosView = float4(input.posView, 1.0);

    // Sample cascade shadowmap
    float shadowFactor = SampleMainDirLightShadowmap(
        StageConstants.shadowMapDI, StageConstants.oneOverShadowmapResolution, surfacePosView, sceneData);

    // Clouds shadow
    float cloudsShadowFactor = SampleCloudsShadow(StageConstants.CloudsShadowmapDI, surfacePosView.xyz, sceneData);

    // Shade
    float3 diffuseRadiance = float3(0.0, 0.0, 0.0);
    float3 specularRadiance = float3(0.0, 0.0, 0.0);
    ShadeSurfaceSceneLights(
        sceneData,
        surfaceMat,
        surfacePosView.xyz,
        shadowFactor * cloudsShadowFactor,
        surfaceMat.occlusion,
        diffuseRadiance,
        specularRadiance);

    float3 viewIncident = normalize(surfacePosView.xyz);
    float NdotV = saturate(-dot(surfaceMat.normal, viewIncident));
    float fresnel = 0.04 + 0.96 * pow(1.0 - NdotV, 5.0);

    float3 color = diffuseRadiance * (1.0 - surfaceMat.transmission)
                 + specularRadiance + surfaceMat.emissiveColor;
    color = ApplyExposure(color, StageConstants.exposureFactorTextureDI);
    color = ClampFP16(color); // FP16 max guard

    PS_OUTPUT output;

    output.color = float4(color, 1.0);
    output.blendFactor = float4(surfaceMat.transmission * (1.0 - fresnel)
                        * surfaceMat.baseColor * (1.0 - surfaceMat.metalness), 1.0);

    if (matData.alphaMode == interop::ALPHAMODE_BLEND)
    {
        output.color *= surfaceMat.opacity;
        output.blendFactor = 1.0 - surfaceMat.opacity * (1.0 - output.blendFactor);
    }

    return output;
}
