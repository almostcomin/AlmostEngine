#pragma once

#include "Core/Math/types.h"
#include "Core/Blob.h"
#include "Core/Signal.h"
#include "Gfx/Math/Util.h"
#include "Gfx/Mesh.h"
#include "Gfx/DataUploader.h"
#include "RHI/Device.h"

namespace alm::gfx
{

inline std::expected<std::pair<std::shared_ptr<alm::rhi::BufferOwner>, alm::SignalListener>, std::string>
CreateIndexBuffer(alm::Blob&& indexData, bool idx32bits, const char* debugName, DataUploader* dataUploader, rhi::Device* device)
{
    rhi::BufferDesc bufferDesc;
    bufferDesc.memoryAccess = rhi::MemoryAccess::Default;
    bufferDesc.shaderUsage = rhi::BufferShaderUsage::ReadOnly;
    bufferDesc.sizeBytes = indexData.size();
    bufferDesc.stride = idx32bits ? sizeof(int32_t) : sizeof(int16_t);

    std::string name = debugName ? debugName : "{null}";
    name.append(" - IndexBuffer");

    auto indexBuffer = std::make_shared<rhi::BufferOwner>();
    *indexBuffer = device->CreateBuffer(bufferDesc, rhi::ResourceState::COPY_DST, name);
    auto uploadResult = dataUploader->UploadBufferData(
        alm::WeakBlob{ indexData },
        indexBuffer->get_weak(),
        rhi::ResourceState::COPY_DST,
        rhi::ResourceState::INDEX_BUFFER | rhi::ResourceState::SHADER_RESOURCE);

    if (uploadResult)
    {
        return std::make_pair(indexBuffer, *uploadResult);
    }
    else
    {
        return std::unexpected("Failed upload data to vertex buffer");
    }
}

inline std::expected<std::pair<std::shared_ptr<alm::rhi::BufferOwner>, alm::SignalListener>, std::string>
CreateVertexBuffer(alm::Blob&& vertexData, int vertexStride, const char* debugName, DataUploader* dataUploader, rhi::Device* device)
{
    rhi::BufferDesc bufferDesc;
    bufferDesc.memoryAccess = rhi::MemoryAccess::Default;
    bufferDesc.shaderUsage = rhi::BufferShaderUsage::ReadOnly;
    bufferDesc.sizeBytes = vertexData.size();
    bufferDesc.stride = vertexStride;

    std::string name = debugName ? debugName : "{null}";
    name.append(" - VertexBuffer");

    auto vertexBuffer = std::make_shared<rhi::BufferOwner>();
    *vertexBuffer = device->CreateBuffer(bufferDesc, rhi::ResourceState::COPY_DST, name);
    auto uploadResult = dataUploader->UploadBufferData(
        alm::WeakBlob{ vertexData },
        vertexBuffer->get_weak(),
        rhi::ResourceState::COPY_DST,
        rhi::ResourceState::SHADER_RESOURCE);

    if (uploadResult)
    {
        return std::make_pair(vertexBuffer, *uploadResult);
    }
    else
    {
        return std::unexpected("Failed upload data to vertex buffer");
    }
}

// Computes smooth per-vertex normals (area weighted) when the source format has none.
inline void GenerateSmoothNormals(const std::vector<uint32_t>& cpuIndices, const std::vector<float3>& vertexPosData, std::vector<uint32_t>& out_vertexNormalData)
{
    const size_t vertexCount = vertexPosData.size();
    std::vector<float3> accumulatedNormals(vertexCount, float3{0.f});

    const size_t indexCount = cpuIndices.size();
    for (size_t idx_i = 0; idx_i + 2 < indexCount; idx_i += 3)
    {
        const uint32_t idx0 = cpuIndices[idx_i + 0];
        const uint32_t idx1 = cpuIndices[idx_i + 1];
        const uint32_t idx2 = cpuIndices[idx_i + 2];

        // Unnormalized cross product weights each vertex contribution by triangle area
        const float3 faceNormal = cross(vertexPosData[idx1] - vertexPosData[idx0], vertexPosData[idx2] - vertexPosData[idx0]);

        accumulatedNormals[idx0] += faceNormal;
        accumulatedNormals[idx1] += faceNormal;
        accumulatedNormals[idx2] += faceNormal;
    }

    out_vertexNormalData.resize(vertexCount);
    for (size_t v_idx = 0; v_idx < vertexCount; v_idx++)
    {
        float3 normal = accumulatedNormals[v_idx];
        if (dot(normal, normal) > 0.f)
        {
            normal = glm::normalize(normal);
        }
        else
        {
            // Vertices not referenced by any index (or only by degenerate triangles) would
            // produce a zero-length normal, which turns into NaN when packed to snorm8
            normal = float3(0.f, 0.f, 1.f);
        }
        out_vertexNormalData[v_idx] = alm::math::VectorToSnorm8(normal);
    }
}

inline void ComputeTangents(const std::vector<uint32_t>& cpuIndices,
    const std::vector<float3>& vertexPosData, const std::vector<float3>& vertexNormalData,
    const std::vector<glm::vec2>& vertexTexCoordData, std::vector<uint32_t>& out_tangentNormalData)
{
    std::vector<float3> computedTangents{ vertexPosData.size(), float3{0.f} };
    std::vector<float3> computedBitangents{ vertexPosData.size(), float3{0.f} };

    for (size_t idx_i = 0; idx_i + 2 < cpuIndices.size(); idx_i += 3)
    {
        const uint32_t idx0 = cpuIndices[idx_i + 0];
        const uint32_t idx1 = cpuIndices[idx_i + 1];
        const uint32_t idx2 = cpuIndices[idx_i + 2];

        const float3& p0 = vertexPosData[idx0];
        const float3& p1 = vertexPosData[idx1];
        const float3& p2 = vertexPosData[idx2];

        const float2& t0 = vertexTexCoordData[idx0];
        const float2& t1 = vertexTexCoordData[idx1];
        const float2& t2 = vertexTexCoordData[idx2];

        float3 dPds = p1 - p0;
        float3 dPdt = p2 - p0;

        float2 dTds = t1 - t0;
        float2 dTdt = t2 - t0;

        float r = 1.0f / (dTds.x * dTdt.y - dTds.y * dTdt.x);
        float3 tangent = r * (dPds * dTdt.y - dPdt * dTds.y);
        float3 bitangent = r * (dPdt * dTds.x - dPds * dTdt.x);

        float tangentLength = length(tangent);
        float bitangentLength = length(bitangent);
        if (tangentLength > 0 && bitangentLength > 0)
        {
            tangent /= tangentLength;
            bitangent /= bitangentLength;

            computedTangents[idx0] += tangent;
            computedTangents[idx1] += tangent;
            computedTangents[idx2] += tangent;
            computedBitangents[idx0] += bitangent;
            computedBitangents[idx1] += bitangent;
            computedBitangents[idx2] += bitangent;
        }
    }

    out_tangentNormalData.resize(vertexPosData.size());
    for (size_t v_idx = 0; v_idx < vertexPosData.size(); v_idx++)
    {
        const float3& normal = vertexNormalData[v_idx];
        float3 tangent = computedTangents[v_idx];
        float3 bitangent = computedBitangents[v_idx];

        float sign = 0;
        float tangentLength = length(tangent);
        float bitangentLength = length(bitangent);
        if (tangentLength > 0 && bitangentLength > 0)
        {
            tangent /= tangentLength;
            bitangent /= bitangentLength;
            float3 cross_b = cross(normal, tangent);
            sign = (dot(cross_b, bitangent) > 0) ? -1.f : 1.f;
        }

        out_tangentNormalData[v_idx] = alm::math::VectorToSnorm8(float4(tangent, sign));
    }
}

inline alm::Blob BuildInterleavedVertexData(const std::vector<float3>& vertexPosData,
    const std::vector<uint32_t>& vertexNormalData, const std::vector<uint32_t>& vertexTangentData,
    const std::vector<glm::vec2>& vertexTexCoordData, Mesh::VertexFormat& out_vertexFormat)
{
    int vertexStride = 0;
    constexpr int posElemSize = sizeof(float3);
    if (!vertexPosData.empty())
        vertexStride += posElemSize;
    constexpr int normalElemSize = sizeof(uint32_t);
    if (!vertexNormalData.empty())
        vertexStride += normalElemSize;
    constexpr int tangentElemSize = sizeof(uint32_t);
    if (!vertexTangentData.empty())
        vertexStride += tangentElemSize;
    constexpr int texCoordElemSize = sizeof(glm::vec2);
    if (!vertexTexCoordData.empty())
        vertexStride += texCoordElemSize;

    alm::Blob vertexData{ (uint8_t*)malloc(vertexStride * vertexPosData.size()), vertexStride * vertexPosData.size() };

    uint32_t vertexOffset = 0;
    // Positions
    if (!vertexPosData.empty())
    {
        uint8_t* dstData = vertexData.data() + vertexOffset;
        for (size_t v_idx = 0; v_idx < vertexPosData.size(); v_idx++)
        {
            *(float3*)dstData = vertexPosData[v_idx];
            dstData += vertexStride;
        }
        out_vertexFormat.PositionOffset = vertexOffset;
        vertexOffset += posElemSize;
    }
    // Normals
    if (!vertexNormalData.empty())
    {
        uint8_t* dstData = vertexData.data() + vertexOffset;
        for (size_t v_idx = 0; v_idx < vertexNormalData.size(); v_idx++)
        {
            *(uint32_t*)dstData = vertexNormalData[v_idx];
            dstData += vertexStride;
        }
        out_vertexFormat.NormalOffset = vertexOffset;
        vertexOffset += normalElemSize;
    }
    // Tangents
    if (!vertexTangentData.empty())
    {
        uint8_t* dstData = vertexData.data() + vertexOffset;
        for (size_t v_idx = 0; v_idx < vertexTangentData.size(); v_idx++)
        {
            *(uint32_t*)dstData = vertexTangentData[v_idx];
            dstData += vertexStride;
        }
        out_vertexFormat.TangentOffset = vertexOffset;
        vertexOffset += tangentElemSize;
    }
    // TexCoords
    if (!vertexTexCoordData.empty())
    {
        uint8_t* dstData = vertexData.data() + vertexOffset;
        for (size_t v_idx = 0; v_idx < vertexTexCoordData.size(); v_idx++)
        {
            *(glm::vec2*)dstData = vertexTexCoordData[v_idx];
            dstData += vertexStride;
        }
        out_vertexFormat.TexCoord0Offset = vertexOffset;
        vertexOffset += texCoordElemSize;
    }
    out_vertexFormat.VertexStride = vertexOffset;

    return vertexData;
}

} // namespace alm::gfx
