#include "Prelude.hlsli"
#include "Common.hlsli"
#include "HeightmapCommon.hlsli"

[ALM_SHADER_TYPE("vertex")]

ALM_REQUIRE_VARIANT(GPU_CULL)
ALM_REQUIRE_SM(6.8; GPU_CULL)

ConstantBuffer<interop::GBufferStageConstats> StageConstants : register(b0);
ConstantBuffer<interop::MeshPassProcessorConstants> DrawConstants : register(b1);

struct VS_OUTPUT
{
    float4 pos                          : SV_POSITION;
    float3 normal                       : NORMAL;           // view space
    float4 tangent                      : TANGENT;          // xyz = tangent, w = handedness (-1 or +1)
    float2 uv                           : TEXCOORD0;
    float3 posWorld                     : TEXCOORD1;
    nointerpolation uint materialIndex  : MATERIAL;
    nointerpolation uint patchIndex     : PATCH_INDEX;
    float3 debugConnectionColor         : COLOR0;
};

void GetLocalSpaceNormalTangent(Texture2D<float> heightsTexture, uint2 textureRes, float2 uv, uint mipLevel, float cellScale,
    out float3 normal, out float4 tangent)
{
    uint texWidth = textureRes.x >> mipLevel;
    uint texHeight = textureRes.y >> mipLevel;
    float2 texelSize = float2(1.0 / texWidth, 1.0 / texHeight);

    float hL = heightsTexture.SampleLevel(linearClampSampler, uv + float2(-texelSize.x, 0), mipLevel).r;
    float hR = heightsTexture.SampleLevel(linearClampSampler, uv + float2(texelSize.x, 0), mipLevel).r;
    float hD = heightsTexture.SampleLevel(linearClampSampler, uv + float2(0, -texelSize.y), mipLevel).r;
    float hU = heightsTexture.SampleLevel(linearClampSampler, uv + float2(0, texelSize.y), mipLevel).r;

    float dx = 2.0 * cellScale * (1u << mipLevel);
    float dy = 2.0 * cellScale * (1u << mipLevel);
    float dHdU = (hR - hL) / dx;
    float dHdV = (hU - hD) / dy;

    normal = normalize(float3(-dHdU, 1.0, -dHdV));

    // Local tangent: X direction in UV coordinates
    tangent.xyz = normalize(float3(1.0, dHdU, 0.0));
    tangent.w = 1.0;
}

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
    StructuredBuffer<interop::HeightmapPatchData> patchDataBuffer = ResourceDescriptorHeap[sceneData.PatchDataBufferDI];

    VS_OUTPUT output;

#if GPU_CULL
    StructuredBuffer<interop::InstancePayload> payloadBuffer = ResourceDescriptorHeap[StageConstants.payloadDI];

    interop::InstancePayload vp = payloadBuffer[startInstance + instanceID];
    interop::InstanceTransformData instanceTransformData = instancesTransformDataBuffer[vp.InstanceIndex];
    interop::MeshData meshData = meshesDataBuffer[vp.MeshIndex];
    output.materialIndex = vp.MaterialIndex;
    uint patchIndex = vp.ExtraDataBaseIdx;
#else
    uint instanceIndex = instanceID + DrawConstants.rawInstanceBaseIdx;
    interop::InstanceTransformData instanceTransformData = instancesTransformDataBuffer[instanceIndex];
    interop::MeshData meshData = meshesDataBuffer[DrawConstants.meshIndex];
    output.materialIndex = DrawConstants.materialIndex;
    uint patchIndex = instanceID + DrawConstants.extraDataBaseIdx;
#endif

    ByteAddressBuffer indexBuffer = ResourceDescriptorHeap[meshData.indexBufferDI];
    ByteAddressBuffer vertexBuffer = ResourceDescriptorHeap[meshData.vertexBufferDI];

    // Patch data
    interop::HeightmapPatchData patchData = patchDataBuffer[patchIndex];
    Texture2D<float> heightsTexture = ResourceDescriptorHeap[patchData.HeightmapTextureDI];

    // Fetch vertex data
    uint baseIndex = GetIndex(indexBuffer, meshData.indexOffsetBytes, meshData.indexSize, vertexID);
    uint vertexBufferOffset = meshData.vertexBufferOffsetBytes + (baseIndex * meshData.vertexStride);

    // Build local pos
    float2 pos2 = LoadVertexAttributeFloat2(vertexBuffer, vertexBufferOffset, meshData.vertexPositionOffset);

    float2 uv = patchData.MinUV + pos2 * patchData.SizeUV;
    uv *= patchData.UVScale;

    float H = heightsTexture.SampleLevel(linearClampSampler, uv, patchData.MipLevel + GetHeightmapMipBias(pos2, patchData.EdgeMask)).r;
    float3 pos = float3(pos2.x, H, pos2.y);

    // Normal & Tangent
    float3 normal;
    float4 tangent;
    GetLocalSpaceNormalTangent(heightsTexture, patchData.TextureResolution, uv, patchData.MipLevel + GetHeightmapMipBias(pos2, patchData.EdgeMask),
        patchData.CellUVScale, normal, tangent);

    // Transform
    float4 posWorld = mul(instanceTransformData.modelMatrix, float4(pos, 1.0f));
    float4 posClip = mul(sceneData.CamViewProjMatrix, posWorld);

    // Normal
    const float3x3 normalMatrix = (float3x3)transpose(instanceTransformData.inverseModelMatrix);
    float3 normalWorld = normalize(mul(normalMatrix, normal));
    float3 normalView = normalize(mul((float3x3)sceneData.CamViewMatrix, normalWorld));

    // Tangent
    float3 tangentWorld = normalize(mul(normalMatrix, tangent.xyz));
    float3 tangentView = normalize(mul((float3x3)sceneData.CamViewMatrix, tangentWorld));

    // Output
    output.pos = posClip;
    output.normal = normalView;
    output.tangent = float4(tangentView, tangent.w);
    output.uv = uv;
    output.posWorld = posWorld.xyz;
    output.patchIndex = patchIndex;

    // For Connectios debug, we are going to pass de debug color in the normalWorld
    if (StageConstants.DebugChannel == DebugChannel_Heightmap_Connections)
    {
        output.debugConnectionColor = GetHeightmapDebugConnectionColor(pos2, patchData.EdgeMask);
    }
    else
    {
        output.debugConnectionColor = float3(0.0, 0.0, 0.0);
    }

    return output;
}

[ALM_SHADER_TYPE("pixel")]

#include "TerrainMaterial.hlsli"
#include "GBuffersCommon.hlsli"

ConstantBuffer<interop::GBufferStageConstats> StageConstants : register(b0);

struct PS_INPUT
{
    float4 pos                      : SV_POSITION;
    float3 normal                   : NORMAL;           // view space
    float4 tangent                  : TANGENT;          // xyz = tangent, w = handedness (-1 or +1)
    float2 uv                       : TEXCOORD0;
    float3 posWorld                 : TEXCOORD1;
    nointerpolation uint materialIndex : MATERIAL;
    nointerpolation uint patchIndex : PATCH_INDEX;
    float3 debugConnectionColor     : COLOR0;
};

typedef GBufferData PS_OUTPUT;

[RootSignature(BindlessRootSignature)]
PS_OUTPUT main(PS_INPUT input, bool isFrontFace : SV_IsFrontFace)
{
    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[StageConstants.sceneDI];
    StructuredBuffer<interop::TerrainMaterialData> materialsBuffer = ResourceDescriptorHeap[sceneData.TerrainMaterialsBufferDI];
    StructuredBuffer<interop::HeightmapPatchData> patchDataBuffer = ResourceDescriptorHeap[sceneData.PatchDataBufferDI];

    interop::TerrainMaterialData matData = materialsBuffer[input.materialIndex];
    interop::HeightmapPatchData patchData = patchDataBuffer[input.patchIndex];

    Texture2D<float> heightsTexture = ResourceDescriptorHeap[patchData.HeightmapTextureDI];

    float4 localPos = mul(patchData.InverseHeightmapMatrix, float4(input.posWorld, 1.0));
    float2 uv = float2(localPos.x, localPos.z);

    // Height sampled from heightmap
    float H = heightsTexture.SampleLevel(linearClampSampler, uv, 0).r;

    // Sampled normal
    float3 sampledNormal;
    {
        // texel size
        float2 ts = float2(1.0 / patchData.TextureResolution.x, 1.0 / patchData.TextureResolution.y);
        // sample heights
        float hL = heightsTexture.SampleLevel(linearClampSampler, uv + float2(-ts.x,     0), patchData.MipLevel).r;
        float hR = heightsTexture.SampleLevel(linearClampSampler, uv + float2( ts.x,     0), patchData.MipLevel).r;
        float hD = heightsTexture.SampleLevel(linearClampSampler, uv + float2(    0, -ts.y), patchData.MipLevel).r;
        float hU = heightsTexture.SampleLevel(linearClampSampler, uv + float2(    0,  ts.y), patchData.MipLevel).r;

        float dHdU = (hR - hL) / (2.0 * patchData.CellSize);
        float dHdV = (hU - hD) / (2.0 * patchData.CellSize);

        float3 normalLocal = normalize(float3(-dHdU, 1.0, -dHdV));

        // transform to world
        float3x3 normalMatrix = float3x3(
            patchData.NormalMatrixCol0.xyz,
            patchData.NormalMatrixCol1.xyz,
            patchData.NormalMatrixCol2.xyz);

        sampledNormal = normalize(mul(normalMatrix, normalLocal));
    }

    PS_OUTPUT output;

    if (StageConstants.DebugChannel == DebugChannel_Heightmap_Heights)
    {
        output.GBuffer0 = float4(H, H, H, 1);
        output.GBuffer1 = float4(0, 0, 0, 1);
        output.GBuffer2 = float4(EncodeNormal(float3(0, 1, 0)), 1.0, 0.0);
        output.GBuffer3 = float4(0, 0, 0, 0);
    }
    else if (StageConstants.DebugChannel == DebugChannel_Heightmap_Slope)
    {
        const float slopeS = 1.0 - sampledNormal.y; // Sin of slope angle
        output.GBuffer0 = float4(slopeS, slopeS, slopeS, 1);
        output.GBuffer1 = float4(0, 0, 0, 1);
        output.GBuffer2 = float4(EncodeNormal(float3(0, 1, 0)), 1.0, 0.0);
        output.GBuffer3 = float4(0, 0, 0, 0);
    }
    else if (StageConstants.DebugChannel == DebugChannel_Heightmap_Normals)
    {
        output.GBuffer0 = float4(sampledNormal * 0.5 + 0.5, 1);
        output.GBuffer1 = float4(0, 0, 0, 1);
        output.GBuffer2 = float4(EncodeNormal(float3(0, 1, 0)), 1.0, 0.0);
        output.GBuffer3 = float4(0, 0, 0, 0);
    }
    else if (StageConstants.DebugChannel == DebugChannel_Heightmap_Connections)
    {
        output.GBuffer0 = float4(input.debugConnectionColor, 1);
        output.GBuffer1 = float4(0, 0, 0, 1);
        output.GBuffer2 = float4(EncodeNormal(float3(0, 1, 0)), 1.0, 0.0);
        output.GBuffer3 = float4(0, 0, 0, 0);
    }
    else if (StageConstants.DebugChannel == DebugChannel_Heightmap_Resolution)
    {
        float2 uv2 = uv * patchData.TextureResolution * patchData.CellSize;
        output.GBuffer0 = CheckerEffect(uv2, patchData.CellSize, float4(0, 0, 0, 1), float4(1, 1, 1, 1));
        output.GBuffer1 = float4(0, 0, 0, 1);
        output.GBuffer2 = float4(EncodeNormal(float3(0, 1, 0)), 1.0, 0.0);
        output.GBuffer3 = float4(0, 0, 0, 0);
    }
    else
    {
        MaterialSample matSample = EvaluateTerrainMaterial(
            H,
            sampledNormal,
            input.normal,
            input.tangent,
            input.uv,
            matData);

        output = EncodeGBuffers(matSample);

        if (StageConstants.DebugChannel == DebugChannel_Heightmap_Patches)
        {
            float2 uv2 = uv / patchData.UVScale;
            uv2 -= patchData.MinUV;
            uv2 /= patchData.SizeUV;

            float2 distToEdgeUV = min(uv2, 1.0 - uv2);
            float2 pixelSizeUV = fwidth(uv2);
            float2 distPixels = distToEdgeUV / pixelSizeUV;
            float minDistPixels = min(distPixels.x, distPixels.y);

            const float borderWidthPixels = 1.0;
            float borderMask = step(minDistPixels, borderWidthPixels);

            float3 borderColor = float3(0.0, 0.0, 0.0);
            output.GBuffer0.xyz = lerp(output.GBuffer0.xyz, borderColor, borderMask);
        }

        if (StageConstants.DebugChannel == DebugChannel_Heightmap_Contours)
        {
            float borderMask = max(
                GetContourLinesMask(input.posWorld.y, 1.0, 1.0),
                GetContourLinesMask(input.posWorld.y, 10.0, 2.0));
            float3 borderColor = float3(0.0, 0.0, 0.0);

            output.GBuffer0.xyz = lerp(output.GBuffer0.xyz, borderColor, borderMask);
        }
    }

    return output;
}
