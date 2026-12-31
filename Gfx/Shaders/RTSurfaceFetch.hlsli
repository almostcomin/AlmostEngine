#ifndef __RT_SURFACE_FETCH_HLSLI__
#define __RT_SURFACE_FETCH_HLSLI__

struct HitSurfaceInfo
{
    float3 WorldPos;
    float3 WorldNormal;
    float4 WorldTangent; // xyz + handedness
    float2 UV;
};

HitSurfaceInfo FetchHitSurface(
    interop::InstanceData instanceData,
    StructuredBuffer<interop::MeshData> meshesDataBuffer,
    uint primitiveIdx,
    float2 barycentrics)
{
    HitSurfaceInfo surface = (HitSurfaceInfo)0;
    
    interop::MeshData meshData = meshesDataBuffer[instanceData.MeshIndex];
    StructuredBuffer<uint> indexBuffer = ResourceDescriptorHeap[meshData.indexBufferDI];
    StructuredBuffer<uint> vertexBuffer = ResourceDescriptorHeap[meshData.vertexBufferDI];
    
    // DXR barycentrics are (b1, b2): corner weights are { 1 - x - y, x, y }
    // for corners { primitiveIdx * 3 + 0, + 1, + 2 }
    const float3 bary = float3(
        1.0 - barycentrics.x - barycentrics.y,
        barycentrics.x,
        barycentrics.y);
    
    const bool hasNormal = meshData.vertexNormalOffset != 0xFFFFFFFF;
    const bool hasTangent = meshData.vertexTangetOffset != 0xFFFFFFFF;

    float3 posCorners[3];
    float3 normalCorners[3];
    float4 tangentCorners[3];
    float2 uvCorners[3];
    
    [unroll]
    for (uint corner = 0; corner < 3; ++corner)
    {
        const uint vertexID = primitiveIdx * 3 + corner;
        const uint baseVertexIndex = GetIndex(indexBuffer, meshData.indexOffsetBytes, meshData.indexSize, vertexID);
        const uint vertexOffset = meshData.vertexBufferOffsetBytes + baseVertexIndex * meshData.vertexStride;

        posCorners[corner] = LoadVertexAttributeFloat3(vertexBuffer, vertexOffset, meshData.vertexPositionOffset);
        uvCorners[corner] = LoadVertexAttributeFloat2(vertexBuffer, vertexOffset, meshData.vertexTexCoord0Offset);
        normalCorners[corner] = hasNormal ?
            Unpack_RGB8_SNORM(LoadVertexAttributeUInt(vertexBuffer, vertexOffset, meshData.vertexNormalOffset)) :
            float3(0.0, 0.0, 0.0);
        tangentCorners[corner] = hasTangent ?
            Unpack_RGBA8_SNORM(LoadVertexAttributeUInt(vertexBuffer, vertexOffset, meshData.vertexTangetOffset)) :
            float4(0.0, 0.0, 0.0, 0.0);
    }
    
    // Interpolate in local space, then transform (affine: same result)
    const float3 posLocal = bary.x * posCorners[0] + bary.y * posCorners[1] + bary.z * posCorners[2];
    surface.WorldPos = mul(instanceData.ModelMatrix, float4(posLocal, 1.0)).xyz;
    surface.UV = bary.x * uvCorners[0] + bary.y * uvCorners[1] + bary.z * uvCorners[2];
        
    const float3 normalLocal = bary.x * normalCorners[0] + bary.y * normalCorners[1] + bary.z * normalCorners[2];
    if (dot(normalLocal, normalLocal) > 1e-12)
    {
        const float3x3 normalMatrix = (float3x3) transpose(instanceData.InverseModelMatrix);
        surface.WorldNormal = normalize(mul(normalMatrix, normalLocal));
    }
    else
    {
        // Geometric fallback: no normal attribute (or degenerate fetched data) -> derive from the face
        const float3 w0 = mul(instanceData.ModelMatrix, float4(posCorners[0], 1.0)).xyz;
        const float3 w1 = mul(instanceData.ModelMatrix, float4(posCorners[1], 1.0)).xyz;
        const float3 w2 = mul(instanceData.ModelMatrix, float4(posCorners[2], 1.0)).xyz;
        const float3 geometricNormal = cross(w1 - w0, w2 - w0);
        surface.WorldNormal = (dot(geometricNormal, geometricNormal) > 1e-12) ?
            normalize(geometricNormal) : float3(0.0, 0.0, 1.0);
    }

    const float4 tangentLocal = bary.x * tangentCorners[0] + bary.y * tangentCorners[1] + bary.z * tangentCorners[2];
    if (dot(tangentLocal.xyz, tangentLocal.xyz) > 1e-12)
    {
        const float3 tangentWorld = normalize(mul(instanceData.ModelMatrix, float4(tangentLocal.xyz, 0.0)).xyz);
        surface.WorldTangent = float4(tangentWorld.xyz, tangentLocal.w);
    }
    else
    {
        // Synthesize a tangent for the TBN frame (also when the fetched one is degenerate)
        const float3 axis = (abs(surface.WorldNormal.y) < 0.999) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        surface.WorldTangent = float4(normalize(cross(axis, surface.WorldNormal)), 1.0);
    }

    return surface;
}

#endif // __RT_SURFACE_FETCH_HLSLI__