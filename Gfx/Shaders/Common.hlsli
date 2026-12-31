#ifndef __COMMON_HLSLI__
#define __COMMON_HLSLI__

#define M_PI 3.14159265358979323846
#define M_INV_PI 0.31830988618379067154
#define POS_INFINITY asfloat(0x7F800000)
#define NEG_INFINITY asfloat(0xFF800000)
#define INFINITE_DEPTH 1e10
#define SMALL_FLOAT 1e-4

// Typically:
//   invMatrix is invViewProjMatrix for world space position reconstruction
//   invMatrix is invProjMatrix for view space position reconstruction
float4 PosReconstruction(float2 uv, float depth, float4x4 invViewProjMatrix)
{
    float4 ndcPos;
    ndcPos.x = uv.x * 2.0 - 1.0;
    ndcPos.y = 1.0 - uv.y * 2.0; // Y flip D3D
    ndcPos.z = depth;
    ndcPos.w = 1.0;
    
    float4 pos = mul(invViewProjMatrix, ndcPos);
    pos /= pos.w;
    return pos;
}

float3 ApplyNormalMap(float3 vNormal, float4 vTangent, float3 tNormal, float2 normalScale)
{    
    // Remap to [-1,1]
    float3 tangentNormal = tNormal * 2.0 - 1.0;
    // Apply scale
    tangentNormal.xy *= normalScale;
    // Build TBN matrix
    float3 N = vNormal;
    float3 T = vTangent.xyz;
    float3 B = cross(N, T) * vTangent.w; // w is headedness
    float3x3 TBN = float3x3(T, B, N);
        
    return normalize(mul(tangentNormal, TBN));
}

uint GetIndex(StructuredBuffer<uint> indexBuffer, uint indexOffsetBytes, uint indexSize, uint vertexID)
{
    if (indexSize == 2)
    {
        // One dword holds an index pair: even in the low 16 bits, odd in the high 16
        const uint word = indexBuffer[(indexOffsetBytes + (vertexID & ~1) * 2) >> 2];
        return (vertexID & 1) ? (word >> 16) : (word & 0xFFFF);
    }
    else
    {
        return indexBuffer[(indexOffsetBytes + vertexID * 4) >> 2];
    }
}

float2 LoadVertexAttributeFloat2(StructuredBuffer<uint> buffer, uint vertexOffsetBytes, uint attributeOffsetBytes)
{
    if (attributeOffsetBytes == 0xFFFFFFFF)
        return float2(0, 0);
    const uint e = (vertexOffsetBytes + attributeOffsetBytes) >> 2;
    return asfloat(uint2(buffer[e], buffer[e + 1]));
};

float3 LoadVertexAttributeFloat3(StructuredBuffer<uint> buffer, uint vertexOffsetBytes, uint attributeOffsetBytes)
{
    if (attributeOffsetBytes == 0xFFFFFFFF)
        return float3(0, 0, 0);
    const uint e = (vertexOffsetBytes + attributeOffsetBytes) >> 2;
    return asfloat(uint3(buffer[e], buffer[e + 1], buffer[e + 2]));
};

uint LoadVertexAttributeUInt(StructuredBuffer<uint> buffer, uint vertexOffsetBytes, uint attributeOffsetBytes)
{
    if (attributeOffsetBytes == 0xFFFFFFFF)
        return 0;
    return buffer[(vertexOffsetBytes + attributeOffsetBytes) >> 2];
}

// Octahedron encoding
float2 EncodeNormal(float3 n)
{
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    float2 enc = n.xy;
    if (n.z < 0.0)
    {
        enc = (1.0 - abs(enc.yx)) * select(enc.xy >= 0.0, 1.0, -1.0);
    }
    return enc * 0.5 + 0.5; // [1,-1] -> [0,1]
}

// Octahedron decoding
float3 DecodeNormal(float2 enc)
{
    enc = enc * 2.0 - 1.0;
    float3 n = float3(enc.xy, 1.0 - abs(enc.x) - abs(enc.y));
    float t = saturate(-n.z);
    n.xy += select(n.xy >= 0.0, -t, t);
    return normalize(n);
}

float3 Unpack_RGB8_SNORM(uint n)
{
    int x = int(n << 24) >> 24;
    int y = int(n << 16) >> 24;
    int z = int(n << 8) >> 24;

    return float3(x, y, z) / 127.0;
}

float4 Unpack_RGBA8_SNORM(uint n)
{
    int x = int(n << 24) >> 24;
    int y = int(n << 16) >> 24;
    int z = int(n << 8) >> 24;
    int w = int(n) >> 24;

    return float4(x, y, z, w) / 127.0;
}

float square(float x)
{
    return x * x;
}

float3 slerp(float3 va, float3 vb, float t)
{
    float dotAB = clamp(dot(va, vb), -1.0, 1.0);
    
    // Use lerp for small angles (more efficient)
    if (dotAB > 0.9995)
    {
        return normalize(lerp(va, vb, t));
    }
    
    float theta = acos(dotAB);
    float sinTheta = sin(theta);
    float coeffA = sin((1.0 - t) * theta) / sinTheta;
    float coeffB = sin(t * theta) / sinTheta;
    
    return coeffA * va + coeffB * vb;
}

// Given v in the range [srcMin,  srcMax] returns it remapes in the range [dstMin, dstMax]
float remap(float v, float srcMin, float srcMax, float dstMin, float dstMax)
{
    return (((v - srcMin) / (srcMax - srcMin)) * (dstMax - dstMin)) + dstMin;
}

// Ray-plane intersection wuth horizontal plane
// Return distance from rayOrigin to intersection point
// Returns -1 if no intersection (parallel ray or wrong direction)
float RayPlaneIntersection(float3 rayOrigin, float3 dir, float planeY)
{
    if (abs(dir.y) < 0.0001f)
        return -1.0f;
    return (planeY - rayOrigin.y) / dir.y;
}

// Generic ray-sphere intersection
// Returns (tNear, tFar). Negative values mean no intersection or behind the ray
float2 RaySphereIntersection(float3 rayOrigin, float3 rayDir, float3 sphereCenter, float sphereRadius)
{
    float3 oc = rayOrigin - sphereCenter;
    float b = dot(oc, rayDir);
    float c = dot(oc, oc) - sphereRadius * sphereRadius;
    float disc = b * b - c;
    if (disc < 0.0)
        return float2(-1.0, -1.0);

    float sqrtDisc = sqrt(disc);
    float q = (b > 0.0) ? (-b - sqrtDisc) : (-b + sqrtDisc);
    float2 result = float2(q, c / q);
    if (b < 0.0)  // swap to ensure tNear <= tFar
        result = result.yx;
    
    return result;
}

float4 CheckerEffect(float2 uv, float squareSize, float4 color0, float4 color1)
{
    float2 cell = floor(uv / squareSize);
    float2 cellPos = frac(uv / squareSize);
    
    float checker = fmod(cell.x + cell.y, 2.0);
    return lerp(color0, color1, checker);
}

// Returns [0, 1]
float InterleavedGradientNoise(float2 pos)
{
    return frac(52.9829189 * frac(0.06711056 * pos.x + 0.00583715 * pos.y));
}

float3 ApplyExposure(float3 color, uint exposureTexDI)
{
    if (exposureTexDI != INVALID_DESCRIPTOR_INDEX)
    {
        Texture2D<float> exposureTex = ResourceDescriptorHeap[exposureTexDI];
        color *= exposureTex.SampleLevel(pointClampSampler, float2(0.0, 0.0), 0.0).r;
    }
    return color;
}

template<typename T>
T ClampFP16(T value)
{
    return min(value, 65504.0);
}

#endif // __COMMON_HLSLI__