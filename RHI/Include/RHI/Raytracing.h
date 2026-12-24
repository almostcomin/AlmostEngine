#pragma once

namespace alm::rhi
{

struct RaytracingASTriangleGeometryDesc 
{
    uint64_t    VertexBufferVA;
    uint32_t    VertexStride;
    rhi::Format VertexFormat;
    uint32_t    VertexCount;
    uint64_t    IndexBufferVA;
    rhi::Format IndexFormat;
    uint32_t    IndexCount;
    bool        Opaque;
};

struct RaytracingASBuildDesc
{
    enum class ASType { BottomLevel, TopLevel };
    enum class ASFlags 
    { 
        None = 0,
        PreferFastTrace = 1 << 0,
        PreferFastBuild = 1 << 1,
        AllowUpdate = 1 << 2
    };

    ASType      Type;
    ASFlags     Flags;
    union
    {
        struct
        {
            const RaytracingASTriangleGeometryDesc* GeometryDescs;
            uint32_t GeometryDescCount;
        } BLAS;
        struct
        {
            uint64_t InstanceDescsVA;
            uint32_t InstanceDescCount;
        } TLAS;
    };
};
ALM_ENUM_CLASS_FLAG_OPERATORS(RaytracingASBuildDesc::ASFlags)

struct RaytracingASPrebuildInfo
{
    uint64_t    ResultDataMaxSizeInBytes;
    uint64_t    ScratchDataSizeInBytes;
    uint64_t    UpdateScratchDataSizeInBytes;
};

struct RaytracingInstanceDesc
{
    float4x4 WorldTransform;    // glm: column-major
    uint32_t InstanceID;
    uint32_t InstanceMask;      // 0 = unused
    uint32_t HitGroupIndex;
    uint32_t Flags;             // TODO
    uint64_t BLASAddress;
};

struct DispatchRaysDesc
{
    uint32_t    Width;
    uint32_t    Height;
    uint32_t    Depth;
    uint64_t    RaygenVA;
    uint64_t    RaygenSize;
    uint64_t    MissVA;
    uint64_t    MissStride;
    uint64_t    MissSize;
    uint64_t    HitGroupVA;
    uint64_t    HitGroupStride;
    uint64_t    HitGroupSize;
    uint64_t    CallableVA;
    uint64_t    CallableStride;
    uint64_t    CallableSize;
};

}