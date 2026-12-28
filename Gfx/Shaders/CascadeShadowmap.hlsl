#include "Prelude.hlsli"
#include "Common.hlsli"

[ALM_SHADER_TYPE("vertex")]

ALM_REQUIRE_VARIANT(ALPHA_TEST, GPU_CULL)
ALM_REQUIRE_SM(6.8; GPU_CULL)

ConstantBuffer<interop::ShadowmapStageConstats> StageConstants : register(b0);
ConstantBuffer<interop::MeshPassProcessorConstants> DrawConstants : register(b1);

struct VS_OUTPUT
{
    float4 pos : SV_POSITION;
#if ALPHA_TEST
    float2 uv : TEXCOORD0;
    nointerpolation uint materialIndex : MATERIAL;
#endif
};

[RootSignature(BindlessRootSignature)]
VS_OUTPUT main(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID
#if GPU_CULL
    , uint startInstance : SV_StartInstanceLocation
#endif
)
{
    VS_OUTPUT output;

    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[StageConstants.sceneDI];
    StructuredBuffer<interop::InstanceTransformData> instancesTransformDataBuffer = ResourceDescriptorHeap[sceneData.InstanceBufferDI];
    StructuredBuffer<interop::MeshData> meshesDataBuffer = ResourceDescriptorHeap[sceneData.MeshesBufferDI];

#if GPU_CULL
    StructuredBuffer<interop::InstancePayload> payloadBuffer = ResourceDescriptorHeap[StageConstants.payloadDI];

    interop::InstancePayload vp = payloadBuffer[startInstance + instanceID];
    interop::InstanceTransformData instanceTransformData = instancesTransformDataBuffer[vp.InstanceIndex];
    interop::MeshData meshData = meshesDataBuffer[vp.MeshIndex];
#if ALPHA_TEST
    output.materialIndex = vp.MaterialIndex;
#endif
#else
    ByteAddressBuffer instancesIndexBuffer = ResourceDescriptorHeap[StageConstants.instancesDI];

    uint actualInstanceId = instanceID + DrawConstants.baseInstanceIdx;
    uint instanceIndex = instancesIndexBuffer.Load(actualInstanceId * 4);
    interop::InstanceTransformData instanceTransformData = instancesTransformDataBuffer[instanceIndex];
    interop::MeshData meshData = meshesDataBuffer[DrawConstants.meshIndex];
#if ALPHA_TEST
    output.materialIndex = DrawConstants.materialIndex;
#endif
#endif

    ByteAddressBuffer indexBuffer = ResourceDescriptorHeap[meshData.indexBufferDI];
    ByteAddressBuffer vertexBuffer = ResourceDescriptorHeap[meshData.vertexBufferDI];

    // Fetch vertex data
    uint baseIndex = GetIndex(indexBuffer, meshData.indexOffsetBytes, meshData.indexSize, vertexID);
    uint vertexBufferOffset = meshData.vertexBufferOffsetBytes + (baseIndex * meshData.vertexStride);

    float3 pos = LoadVertexAttributeFloat3(vertexBuffer, vertexBufferOffset, meshData.vertexPositionOffset);

    // Transform
    float4 posWorld = mul(instanceTransformData.modelMatrix, float4(pos, 1.0f));
    float4 posClip = mul(sceneData.ShadowMapWorldToClipMatrix, posWorld);
    output.pos = posClip;

#if ALPHA_TEST
    float2 uv0 = LoadVertexAttributeFloat2(vertexBuffer, vertexBufferOffset, meshData.vertexTexCoord0Offset);
    output.uv = uv0;
#endif

    return output;
}

[ALM_SHADER_TYPE("pixel")]

#include "Material.hlsli"

ALM_REQUIRE_VARIANT(ALPHA_TEST)

ConstantBuffer<interop::ShadowmapStageConstats> StageConstants : register(b0);

struct PS_INPUT
{
    float4 position : SV_Position;
#if ALPHA_TEST
    float2 uv : TEXCOORD0;
    nointerpolation uint materialIndex : MATERIAL;
#endif
};

[RootSignature(BindlessRootSignature)]
void main(PS_INPUT input)
{
#if ALPHA_TEST
    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[StageConstants.sceneDI];
    StructuredBuffer<interop::MaterialData> materialsBuffer = ResourceDescriptorHeap[sceneData.MaterialsBufferDI];
    interop::MaterialData matData = materialsBuffer[input.materialIndex];

    float alpha = SampleBaseColorAlpha(input.uv, matData);
    clip(alpha - matData.alphaCutoff);
#endif
}
