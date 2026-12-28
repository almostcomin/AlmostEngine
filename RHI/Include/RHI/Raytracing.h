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

struct RaytracingSBTDesc
{
    RaytracingPipelineStateHandle   PSO;
    std::string                     RaygenExport;              // 1 record
    std::vector<std::string>        MissExports;               // N records
    std::vector<std::string>        HitGroupExports;           // M records
};

struct RaytracingSBT
{
    BufferOwner Buffer;      // upload, filled by the backend
    uint64_t    RaygenVA, RaygenSize;
    uint64_t    MissVA, MissStride, MissSize;
    uint64_t    HitGroupVA, HitGroupStride, HitGroupSize;
};

struct DispatchRaysDesc
{
    uint32_t    Width, Height, Depth;
    uint64_t    RaygenVA, RaygenSize;
    uint64_t    MissVA, MissStride, MissSize;
    uint64_t    HitGroupVA, HitGroupStride, HitGroupSize;
    uint64_t    CallableVA, CallableStride, CallableSize;
};

}