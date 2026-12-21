#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"
#include "GBuffersCommon.hlsli"
#include "Common.hlsli"

[shader("vertex")]

// ALM_REQUIRE_VARIANT(GPU_CULL)
// ALM_REQUIRE_SM(6.8; GPU_CULL)

ConstantBuffer<interop:: GBufferStageConstats> StageConstants : register(b0);
ConstantBuffer<interop:: MeshPassProcessorConstants> DrawConstants : register(b1);

struct VS_OUTPUT
{
    float4 pos : SV_POSITION;
    float3 normal : NORMAL;
    float4 tangent : TANGENT; // xyz = tangent, w = handedness (-1 or +1)    
    float2 uv : TEXCOORD0;
    nointerpolation uint materialIndex : MATERIAL;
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
    float4 posClip = mul(sceneData.CamViewProjMatrix, posWorld);
        
    // Normal
    const float3x3 normalMatrix = (float3x3) transpose(instanceTransformData.inverseModelMatrix);
    float3 normalWorld = normalize(mul(normalMatrix, normal));
    float3 normalView = normalize(mul((float3x3) sceneData.CamViewMatrix, normalWorld));
    
    // Tangent
    float3 tangentWorld = normalize(mul(instanceTransformData.modelMatrix, float4(tangent.xyz, 0.0)).xyz);
    float3 tangentView = normalize(mul((float3x3) sceneData.CamViewMatrix, tangentWorld));
                
    output.pos = posClip;
    output.normal = normalView;
    output.tangent = float4(tangentView, tangent.w);
    output.uv = uv0;
    return output;
}

[shader("pixel")]

// ALM_REQUIRE_VARIANT(ALPHA_TEST)

ConstantBuffer<interop:: GBufferStageConstats> StageConstants : register(b0);

struct PS_INPUT
{
    float4 pos : SV_POSITION;
    float3 normal : NORMAL;
    float4 tangent : TANGENT; // xyz = tangent, w = handedness (-1 or +1)
    float2 uv : TEXCOORD0;
    nointerpolation uint materialIndex : MATERIAL;
};

typedef GBufferData PS_OUTPUT;

[RootSignature(BindlessRootSignature)]
PS_OUTPUT main(PS_INPUT input, bool isFrontFace : SV_IsFrontFace)
{
    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[StageConstants.sceneDI];
    StructuredBuffer<interop::MaterialData> materialsBuffer = ResourceDescriptorHeap[sceneData.MaterialsBufferDI];
    
    interop::MaterialData matData = materialsBuffer[input.materialIndex];
    
    MaterialTextureSample texturesSample = SampleMaterialTextures(input.uv, matData);
    MaterialSample matSample = EvaluateSceneMaterial(input.normal, input.tangent, matData, texturesSample, isFrontFace);
    
#if ALPHA_TEST
    clip(matSample.opacity - matData.alphaCutoff);
#endif

    PS_OUTPUT output = EncodeGBuffers(matSample);
            
    return output;
}
