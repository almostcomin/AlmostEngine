#ifndef __SHADERS_INTEROP_RENDERRESOURCES_H__
#define __SHADERS_INTEROP_RENDERRESOURCES_H__

#include "Interop.h"

// Structs wich name end in 'Constants' are tipically constant buffer (being SceneConstants the only one at the moment of writing this comment)
// Any other can be structured buffer data or root constants
// Special care needed for the alignment rules: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-packing-rules

namespace interop
{
    SHADER_CONSTANT(ALPHAMODE_OPAQUE, 0);
    SHADER_CONSTANT(ALPHAMODE_MASK, 1);
    SHADER_CONSTANT(ALPHAMODE_BLEND, 2);

    SHADER_CONSTANT(CULLMODE_BACK, 0);
    SHADER_CONSTANT(CULLMODE_FRONT, 1);
    SHADER_CONSTANT(CULLMODE_NONE, 2);

    // Back-to-front sorted domains: Transmissive{Opaque,AlphaTested,AlphaBlended} = bits 3,4,5
    // (must match alm::gfx::MaterialDomain enum order)
    SHADER_CONSTANT(BackToFrontDomainMask, (1u << 3) | (1u << 4) | (1u << 5));

    SHADER_CONSTANT(SORTED_TRANSMISSIVE_CAPACITY, 2048);

    // Bucket = (MaterialDomain, CullMode) pair. Counts must match the C++ enums
    // (static_asserts live in GpuSceneBuffers.cpp).
    static const uint MaterialDomainCount = 7;  // Opaque, AlphaTested, AlphaBlended, 
    // TransmissiveOpaque, TransmissiveAlphaTested, TransmissiveAlphaBlended, Terrain
    static const uint CullModeCount = 3;        // Back, Front, None
    static const uint BucketCount = MaterialDomainCount * CullModeCount;

    SHADER_CONSTANT(BACK_TO_FRONT_BASE, 65536 + 65536); // kBackToFrontBase

    struct ClearBufferConstants
    {
        BufferReadWriteIndex bufferDI;
        uint bufferElementCount; // uints
        uint clearValue;
    };

    struct ClearTextureConstants
    {
        TextureStorageViewIndex textureDI;
        uint2 textureDim;
        uint _padding0;
        float4 clearValue;
    };

    struct BlitGraphicsConstants
    {
        TextureSampledViewIndex textureDI;
    };

    struct BlitComputeConstants
    {
        TextureSampledViewIndex srcTextureDI;
        TextureStorageViewIndex dstTextureDI;
        uint2 viewBegin;
        uint2 viewEnd;
    };

    struct GenMipsConstants
    {
        TextureSampledViewIndex srcMipDI;
        TextureStorageViewIndex dstMipDI;
    };

    struct LinearizeDepthConstants
    {
        TextureSampledViewIndex srcDepthTexDI;
        TextureStorageViewIndex outLinearDepthTexDI;
        uint width; // texture width in pixels
        uint height;// texture height in pixels
        float nearPlaneDist;
    };

    struct InstanceData
    {
        float4x4 ModelMatrix;
        float4x4 InverseModelMatrix;
        uint MeshIndex;
        uint MaterialIndex;
    };

    struct InstanceCullData
    {
        float4 BoundsSphere;    // xyz = center, w = radius
        uint BatchIndex;
        uint Flags;             // CastShadows, etc.
    };

    struct MeshData
    {
        BufferReadOnlyIndex indexBufferDI;
        uint indexSize;
        uint indexOffsetBytes;
        BufferReadOnlyIndex vertexBufferDI;
        uint vertexBufferOffsetBytes;
        uint vertexStride;
        uint vertexPositionOffset;
        uint vertexNormalOffset;
        uint vertexTangetOffset;
        uint vertexTexCoord0Offset;
        uint vertexTexCoord1Offset;
        uint vertexColorOffset;
        uint materialIdx;
        uint3 _padding0;
    };

    struct MaterialData
    {
        TextureSampledViewIndex baseColorTextureDI;     // offset 0
        TextureSampledViewIndex emissiveTextureDI;      // offset 4
        TextureSampledViewIndex metalRoughTextureDI;    // offset 8
        TextureSampledViewIndex occlusionTextureDI;     // offset 12
        TextureSampledViewIndex normalTextureDI;        // offset 16
        TextureSampledViewIndex transmissionTextureDI;  // offset 20
        float2 normalScale;                             // offset 24
        float4 baseColor; // rgb + opacity              // offset 32
        float3 emissiveColor;                           // offset 48
        float occlusion;                                // offset 60
        float metalness;                                // offset 64
        float roughness;                                // offset 68
        float alphaCutoff;                              // offset 72
        float transmission;                             // offset 76
        uint alphaMode;                                 // offset 80
        uint cullMode;                                  // offset 84
        uint2 _padding0;
    };                                                  // size 96

    struct TerrainMaterialLayer
    {
        TextureSampledViewIndex BaseColorTextureDI;
        TextureSampledViewIndex NormalTextureDI;
        TextureSampledViewIndex MetalRoughTextureDI;
        float UVScale;
        float3 BaseColorTint;
        float Roughness;
        float Metalness;
        uint3 _padding0;
    };

    struct TerrainMaterialData
    {
        TerrainMaterialLayer GroundLayer;
        TerrainMaterialLayer SlopeLayer;
        TerrainMaterialLayer PeakLayer;
        float SlopeAngleStartCos;
        float SlopeAngleEndCos;
        float HeightTransitionStart;
        float HeightTransitionEnd;
        float SlopeBlendSharpness;
    };

    struct DirLightData
    {
        float3 viewSpaceDirection;
        float illuminance;
        float3 color;
        float tanHalfAngularSize; // tan of the half angular size of the light source (e.g. the sun disc)
    };

    struct PointLightData
    {
        float3 viewSpacePosition;
        float range;
        float3 color;
        float intensity;
        float radius; // radius of the light source
        uint _padding[3];
    };

    struct SpotLightData
    {
        float3 viewSpacePosition;
        float range;
        float3 viewSpaceDirection;
        float intensity;
        float3 color;        
        float radius;   // Radius of the light source sphere in world units. 0 means punctual.
        float cosInnerAngle;
        float cosOuterAngle;
        uint _padding[2];
    };

    struct HeightmapPatchData
    {
        float2 MinUV;           
        float2 UVScale;
        float SizeUV;                       // offset 4
        uint MipLevel;
        uint2 TextureResolution;
        // 3x3 normal matrix, stored as 3 float4 columns (w unused)
        float4 NormalMatrixCol0;            // offset 8
        float4 NormalMatrixCol1;
        float4 NormalMatrixCol2;
        float4x4 InverseHeightmapMatrix;    // offset 20
        uint EdgeMask;                      // bits: bit0=N Low?, bit1=S Low?, bit2=E Low?, bit3=W Low?
        float CellSize;
        float CellUVScale;
        TextureSampledViewIndex HeightmapTextureDI; 
    }; // size 40 * 4 = 160 bytes

    // Warning! can't use _padding[2] since in a constant buffer each array element consumes 4 bytes:
    // https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-packing-rules#more-aggressive-packing
    // TODO: Split this in two buffers: Per scene & per render-view
    struct SceneConstants
    {
        float2 ScreenResolution;
        float2 InvScreenResolution;
        float2 ViewportResolution;
        float2 InvViewportResolution;
        float ScreenAspect;
        float ViewportAspect;
        float Time;
        float DeltaTime;
        float4 MouseState;                      // .xy pos, .zw: leftBtn, rightBtn

        // Camera
        float4x4 CamViewProjMatrix;             // offset 12
        float4x4 InvCamViewProjMatrix;          // offset 28
        float4x4 CamViewMatrix;                 // offset 44
        float4x4 InvCamViewMatrix;              // offset 60
        float4x4 CamProjMatrix;                 // offset 76
        float4x4 InvCamProjMatrix;              // offset 92
        float3 CamWorldPos;                     // offset 108
        uint _padding0;
        float3 CamWorldDir;                     // offset 112
        float CamZNear;
        float4 FrustumPlanes[6];                // offset 116

        // Shadomap matrices
        float4x4 ShadowMapWorldToClipMatrix;    // offset 140
        float4x4 ShadowMapViewToClipMatrix;     // offset 156
        float4 ShadowCasterPlanes[6];           // offset 172
        // Clouds shadowmap
        float4x4 CloudsShadowmapWorldToClipMatrix;
        float3 CloudsShadowmapSunPosition;
        uint _padding1;

        // Sky/ambient light
        float4 AmbientTop;      // rgb
        float4 AmbientBottom;   // rgb

        // Lights
        uint MainDirLightEnabled;
        uint3 _padding2;
        DirLightData MainDirLight;
        uint DirLightCount;
        BufferReadOnlyIndex DirLightsDataDI;    // DirLightData
        uint PointLightCount;
        BufferReadOnlyIndex PointLightsDataDI;  // PointLightData
        uint SpotLightCount;
        BufferReadOnlyIndex SpotLightsDataDI;   // SpotLightData

        // Global descriptors indices
        BufferReadOnlyIndex InstanceBufferDI;   // InstanceData
        BufferReadOnlyIndex MeshesBufferDI;     // MeshData
        BufferReadOnlyIndex MaterialsBufferDI;  // MaterialData
        BufferReadOnlyIndex TerrainMaterialsBufferDI; // TerrainMaterialData
        BufferReadOnlyIndex PatchDataBufferDI;  // HeightmapPatchData

        TextureSampledViewIndex ExposureFactorTextureDI;

        uint IBLEnabled;
        TextureSampledViewIndex IBLLambCubemapTextureDI;
        TextureSampledViewIndex IBLGGXCubemapTextureDI;
        uint IBLGGXCubeMipCount;
        float IBLIntensity;
    };

    struct DepthPrepassStageConstants
    {
        BufferUniformIndex sceneDI;         // SceneConstants
        BufferReadOnlyIndex instancesDI;    // array of uint32 (indices to SceneConstants::instanceBufferDI)
        BufferReadOnlyIndex payloadDI;      // InstancePayload
    };

    struct GBufferStageConstats
    {
        BufferUniformIndex sceneDI;         // SceneConstants
        BufferReadOnlyIndex instancesDI;    // array of uint32 (indices to SceneConstants::instanceBufferDI)
        BufferReadOnlyIndex payloadDI;      // InstancePayload
        uint DebugChannel;                  // GBuffersRenderStage::DebugChannel
    };

    struct ShadowmapStageConstats
    {
        BufferUniformIndex sceneDI;         // SceneConstants
        BufferReadOnlyIndex instancesDI;    // array of uint32 (indices to SceneConstants::instanceBufferDI)
        BufferReadOnlyIndex payloadDI;      // InstancePayload
    };

    struct WBOITAccumStageConstants
    {
        BufferUniformIndex sceneDI;         // SceneConstants
        TextureSampledViewIndex shadowMapDI;
        float2 oneOverShadowmapResolution;
        TextureSampledViewIndex CloudsShadowmapDI;
        BufferReadOnlyIndex instancesDI;    // array of uint32 (indices to SceneConstants::instanceBufferDI)
        BufferReadOnlyIndex payloadDI;      // InstancePayload
        TextureSampledViewIndex exposureFactorTextureDI;
    };

    struct WBOITResolveStageConstants
    {
        TextureSampledViewIndex accumDI;
        TextureSampledViewIndex revealageDI;
    };

    struct TransmissiveStageConstants
    {
        BufferUniformIndex sceneDI;         // SceneConstants
        TextureSampledViewIndex shadowMapDI;
        float2 oneOverShadowmapResolution;
        TextureSampledViewIndex CloudsShadowmapDI;
        BufferReadOnlyIndex instancesDI;    // array of uint32 (indices to SceneConstants::instanceBufferDI)
        BufferReadOnlyIndex payloadDI;      // InstancePayload
        TextureSampledViewIndex exposureFactorTextureDI;
    };

    struct WireframeStageConstats
    {
        BufferUniformIndex sceneDI;         // SceneConstants
        BufferReadOnlyIndex instancesDI;    // array of uint32 (indices to SceneConstants::instanceBufferDI)
        BufferReadOnlyIndex payloadDI;      // InstancePayload
    };

    struct MeshPassProcessorConstants
    {
        uint baseInstanceIdx;               // Base index into Visibily Buffer
        uint rawInstanceBaseIdx;            // Base index into InstanceData
        uint meshIndex;                     // Index into MeshData Buffer
        uint materialIndex;                 // Index into MaterialData Buffer
        uint extraDataBaseIdx;              // Base offset for shader-specific extra data buffers. Heightmap PatchData base for instance.
    };

    struct BatchTableEntry
    {
        uint MeshIndex;
        uint MaterialIndex;
        uint ExtraDataBaseIdx;
        uint PayloadRegionOffset;
        uint IndexCount;
        uint BucketFirstBatchIndex;
        uint BucketIdx;                     // (domain * CullModeCount + cullMode) of this batch
    };

    struct IndirectDrawCommand
    {
        uint VertexCountPerInstance;        // = IndexCount (prefill desde BatchTable)
        uint InstanceCount;
        uint StartVertexLocation;           // Always prefilled to 0; no vertex-buffer indirection, so the draw ignores it
        uint StartInstanceLocation;
    };

    struct InstancePayload
    {
        uint InstanceIndex;
        uint MeshIndex;
        uint MaterialIndex;
        uint ExtraDataBaseIdx;
    };

    struct StagedTransmissiveInstance
    {
        uint key;
        uint indexCount;
        InstancePayload payload;
    };

    struct CullingConstants
    {
        BufferUniformIndex   SceneDI;               // SceneConstants
        BufferReadWriteIndex SparseCameraArgsDI;    // IndirectDrawCommand
        BufferReadWriteIndex CompactedCameraArgsDI; // IndirectDrawCommand
        BufferReadWriteIndex CameraCountsDI;        // uint32
        BufferReadWriteIndex CameraPayloadDI;       // InstancePayload
        BufferReadWriteIndex SparseShadowArgsDI;    // IndirectDrawCommand
        BufferReadWriteIndex CompactedShadowArgsDI; // IndirectDrawCommand
        BufferReadWriteIndex ShadowCountsDI;        // uint32
        BufferReadWriteIndex ShadowPayloadDI;       // InstancePayload
        BufferReadWriteIndex TransmissiveStagingDI; // StagedTransmissiveInstance
        BufferReadWriteIndex TransmissiveStagedCountDI; // uint32
        BufferReadOnlyIndex  BatchTableDI;          // BatchTableEntry
        BufferReadOnlyIndex  CullDataDI;            // InstanceCullData
        uint BatchCount;                            // BatchTable.size()
        uint StaticInstanceCount;
        uint TotalInstanceCount;                    // Static + transient
        uint StaticInstanceCapacity;                // GpuSceneBuffers::kMaxStaticInstanceCount
        uint ShadowEnabled;
        BufferReadWriteIndex StatsBufferDI;         // CullingStats
    };

    // Per-bucket culling stats (bucket = domain + cull face). "Total" counts instances
    // eligible for the frustum test (alive + Visible flag); "Visible" counts the ones
    // that passed it (= exactly what the indirect draws of that bucket submit).
    struct CullingBucketStats
    {
        uint CameraTotalInstances;
        uint CameraVisibleInstances;
        uint CameraTotalPrimitives;
        uint CameraVisiblePrimitives;
        uint ShadowTotalInstances;
        uint ShadowVisibleInstances;
        uint ShadowTotalPrimitives;
        uint ShadowVisiblePrimitives;
    };

    struct CullingStats
    {
        CullingBucketStats Buckets[BucketCount];
    };

    struct DeferredLightingConstants
    {
        BufferUniformIndex sceneDI;
        TextureSampledViewIndex sceneDepthDI;
        TextureSampledViewIndex shadowMapDI;
        TextureSampledViewIndex GBuffer0DI;

        TextureSampledViewIndex GBuffer1DI;
        TextureSampledViewIndex GBuffer2DI;
        TextureSampledViewIndex GBuffer3DI;
        TextureSampledViewIndex SSAO_DI;

        TextureSampledViewIndex CloudsShadowmapDI;
        float2 oneOverShadowmapResolution;

        uint2 _padding0;
    };

    struct MaterialChannelDebugConstants
    {
        BufferUniformIndex SceneConstantsDI;
        TextureSampledViewIndex SceneDepthDI;
        TextureSampledViewIndex GBuffer0DI;
        TextureSampledViewIndex GBuffer1DI;
        TextureSampledViewIndex GBuffer2DI;
        TextureSampledViewIndex GBuffer3DI;
        TextureSampledViewIndex SSAO_DI;
        TextureSampledViewIndex ShadowmapDI;
        float2 oneOverShadowmapResolution;
        BufferASIndex TLAS_DI;

        uint MaterialChannel;
        uint _padding0;
    };

    struct RTDeferredLightingConstants
    {
        BufferUniformIndex SceneConstantsDI;
        TextureSampledViewIndex SceneDepthDI;
        TextureSampledViewIndex GBuffer0DI;
        TextureSampledViewIndex GBuffer1DI;

        TextureSampledViewIndex GBuffer2DI;
        TextureSampledViewIndex GBuffer3DI;
        TextureSampledViewIndex SSAO_DI;
        TextureSampledViewIndex CloudsShadowmapDI;

        TextureStorageViewIndex OutputTexDI;
        BufferASIndex TLAS_DI;

        uint2 _padding0;
    };

    struct DebugStageBBoxes
    {
        BufferUniformIndex sceneDI;
        BufferReadOnlyIndex aaboxDI;
    };

    struct DebugStageS2H
    {
        BufferUniformIndex sceneDI;
        TextureStorageViewIndex inputTextureDI;
        TextureStorageViewIndex outputTextureDI;
        TextureSampledViewIndex GBuffer2DI;
    };

    struct LineStageConstants
    {
        BufferUniformIndex sceneDI;
        BufferReadOnlyIndex lineVerticesDI;
        float cutDistance; // <= 0 disables the camera distance cut
        float _padding0;
    };

    struct LineVertex
    {
        float3 pos;
        uint _padding0;
        float4 color; // rgb + alpha, resolved in the shader (blending)
    };

    struct AABB
    {
        float3 min;
        uint _padding0;
        float3 max;
        uint _padding1;
    };

    struct CompositeConstants
    {
        TextureSampledViewIndex sceneTextureDI;
        TextureSampledViewIndex uiTextureDI;
        uint colorSpace; // st::rhi::ColorSpace
        uint _padding0;  // keeps the float2s 8-aligned as in the HLSL cbuffer (glm types are 4-aligned)
        float2 viewportOrigin;
        float2 viewportSize;
    };

    struct TonemapConstants
    {
        TextureSampledViewIndex InputColorTextureDI;
        TextureSampledViewIndex InputExposureRatioTextureDI;
        TextureStorageViewIndex OutputTextureDI;
        uint _padding0;
        uint2 TextureDims;
        float PaperWhiteScale; // paper white nits over the 203 nits reference white
    };

    struct BuildLuminanceHistogramConstants
    {
        TextureSampledViewIndex inputTextureDI;
        BufferReadWriteIndex outputHistogramBufferDI; // 256 4-byte (uint32) elements
        BufferReadWriteIndex outputStatsBufferDI;
        uint _padding;
        uint2 viewBegin;
        uint2 viewEnd;
        float minLogLuminance;
        float oneOverLogLuminanceRange;
    };

    struct ComputeExposureConstants
    {
        BufferReadOnlyIndex inputHistogramBufferDI;
        TextureSampledViewIndex inputPrevExposureTextureDI;
        TextureStorageViewIndex outputAvgLuminanceTextureDI;
        TextureStorageViewIndex outputExposureTextureDI;
        TextureStorageViewIndex outputExposureRatioTextureDI;
        BufferReadWriteIndex outputStatsBufferDI;
        uint pixelCount;
        uint autoExposure; // bool
        float EV100;
        float minLogLuminance;
        float logLuminanceRange;
        float timeDelta;
        float adaptionSpeedUp;
        float adaptionSpeedDown;
        float middleGray;
    };

    struct TonemappingStatsBuffer
    {
        uint minLuminance;  // float bits: InterlockedMin/Max targets (atomics need uint dests)
        uint maxLuminance;  // float bits
        float avgLuminance;
        float avgBin;
    };

    struct SSAOConstants
    {
        BufferUniformIndex sceneDI;
        TextureSampledViewIndex depthTextureDI;
        TextureSampledViewIndex normalsTextureDI; // GBuffer2.xz
        TextureStorageViewIndex outputAOTextureDI;
        uint textureWidth;          // offset 16
        uint textureHeight;
        float radiusWorld;
        float invBackgroundViewDepth;
        float2 clipToWindowScale;   // offset 32
        float2 clipToWindowBias;
        float2 windowToClipScale;   // offset 48
        float2 windowToClipBias;
        float2 clipToView;          // offset 64
        float radiusToScreen;
        float power;
        float surfaceBias;          // offset 80
    };

    struct BilaterialBlurConstants
    {
        TextureSampledViewIndex inputTextureDI;
        TextureSampledViewIndex depthTextureDI; // linearized
        TextureStorageViewIndex outputTextureDI;
        float textureWidth;
        float textureHeight;
    };

    struct BloomDownsampleConstants
    {
        TextureSampledViewIndex inputTextureDI;
        TextureStorageViewIndex outputTextureDI;
        uint2 outputTexResolution;
        float2 inputTexInvResolution;
        uint2 _padding0;
    };

    struct BloomUpsampleConstants
    {
        TextureSampledViewIndex inputTextureDI;
        TextureStorageViewIndex outputTextureDI;
        float2 outputTexInvResolution;
        uint2 outputTexResolution;
        float filterRadius;
        float blendFactor;
    };

    struct BloomMixConstants
    {
        TextureSampledViewIndex sceneTextureDI;
        TextureSampledViewIndex bloomTextureDI;
        float bloomStrength;
    };

    struct SimpleSkyData
    {
        float3 directionToLight;
        float angularSizeOfLight;
        float3 discColor;
        float glowSize;
        float3 skyColor;
        float glowIntensity;
        float3 horizonColor;
        float horizonSize;
        float3 groundColor;
        float glowSharpness;
        float3 directionUp;
        float aspect;
        float2 resolution;
    };

    struct SimpleSkyConstants
    {
        float4x4 matClipToTranslatedWorld;
        TextureSampledViewIndex exposureFactorTextureDI;
        BufferUniformIndex skyDataDI; // SimpleSkyData
    };

    struct CubemapSkyConstants
    {
        float4x4 matClipToTranslatedWorld;
        TextureSampledViewIndex cubemapTextureDI;
        TextureSampledViewIndex exposureFactorTextureDI;
        float IBLIntensity;
    };

    struct AtmosSkyData
    {
        float3 ToSunDirection;
        float AtmosRadius;
        float3 SunColor;
        float SunIlluminance;       // Sun illuminance in lux (drives Rayleigh/Mie in-scattering)
        float3 EarthCenter;
        float EarthRadius;
        float3 bR;                  // Rayleigh scattering coefficients at sea level (per meter)
        float Hr;                   // Rayleigh scale height
        float3 bM;                  // Mie scattering coefficients at sea level (per meter)
        float Hm;                   // Mie scale height
        float3 SunRadiance;         // Sun bright for the sun disk
        float G;                    // Mie anisotropy
        float SunAngularRadius;     // Sun radius angular size
        float SunAngularRadiusCos;  // Cosine of sun radius
        float SunEdgeAAFalloff;
        TextureSampledViewIndex LinearDepthTexDI;
        float3 CameraForward;
        uint NumSteps;
        uint NumLightSteps;
        TextureStorageViewIndex SceneColorDI;
        float2 SceneColorTexSize;
    };

    struct AtmosSkyConstants
    {
        float4x4 matClipToTranslatedWorld;
        float3 CameraPosition;
        TextureSampledViewIndex exposureFactorTextureDI;
        BufferUniformIndex AtmosSkyDataDI;  // AtmosSkyData
    };

    struct CloudsShapeData
    {
        TextureSampledViewIndex BaseShapeTexture;
        TextureSampledViewIndex DetailTexture;
        float2 WindOffset;

        float2 WindDir;
        float ShapeScale;
        float DetailScale;

        float DetailErosionStrength;
        float Coverage;
        float StratusWeight;
        float CumulusWeight;

        float CumulonimbusWeight;
        float CloudLayerMinH;
        float CloudLayerMaxH;
        uint _padding0;

        float3 EarthCenter;
        float EarthRadius;

        float InvCloudLayerThickness;
        float muT;
        float muS;
        float Albedo;

        float AnimTime;
        float ShearTiltMeters;
        float SwayAmpMeters;
        float SwaySpeed;

        float SwirlSpeed;
        float SwirlRadius;
        float MorphSpeed;
        uint _padding1;
    };

    struct CloudsData
    {
        TextureStorageViewIndex DstTextureDI;
        TextureSampledViewIndex CloudsShadowMapDI;
        uint2 DstTextureSize;

        TextureSampledViewIndex linearDepthTexDI;
        TextureSampledViewIndex prevCloudsTexDI;
        float cloudFadeDistance;
        uint _padding1;

        float3 toSunDirection;
        uint _padding2;

        float3 cameraForward;
        uint _padding3;

        uint maxSteps;
        uint lightSteps;
        uint2 _padding4;

        float4x4 matPrevFrameViewProj;

        float3 sunT;
        float invCloudFadeDistance;

        float3 sunB;
        uint multiScatterOctaves;

        float ambientStrength;
        float multiScatterEccentricity;
        float multiScatterContribution;
        uint _padding5;

        float3 sunRadiance;
        float multiScatterOcclusion;

        float3 sunIrradiance;
        float phaseGForward;

        float phaseGBackward;
        float multiScatterBaseG;
        float powderStrength;
        float powderEdgeWidth;

        uint volumetricShadows;
        float depthThreshold;
        float blendFactor;
        uint _padding6;

        float4x4 ShadowWorldToClip;
        float3 SunPos;
        uint _padding7;
    };

    struct CloudsConstants
    {
        float4x4 matClipToTranslatedWorld;
        float3 cameraPosition;
        BufferUniformIndex cloudsShapeDataDI;   // CloudsShapeData
        BufferUniformIndex cloudsDataDI;        // CloudsData
        uint frameCounter;
        uint debugChannel;
    };

    struct CloudsCompositeConstants
    {
        TextureSampledViewIndex CloudsTextureDI;
        TextureSampledViewIndex ExposureFactorTextureDI;
    };

    struct CloudsShadowmapData
    {
        TextureStorageViewIndex DstTextureDI;
        TextureSampledViewIndex LinearDepthTexDI;
        TextureSampledViewIndex CloudsBaseShapeTexture;
        TextureSampledViewIndex CloudsDetailTexture;
        uint2 DstTextureSize;
        uint2 _padding0;
        float4x4 MatClipToTranslatedWorld;
        float3 SunPos;
        uint _padding1;
        float3 SunDir;
        float zNear;
        uint RayMarchStepCount;
        float muT;
        uint2 _padding2;
    };

    struct CloudsShadowmapConstants
    {
        BufferUniformIndex CloudsShapeDataDI;     // CloudsShapeData
        BufferUniformIndex CloudsShadowmapDataDI; // CloudsShadowmapData
    };

    struct HeightmapDebugConstants
    {
        TextureStorageViewIndex inputTextureDI;
        TextureStorageViewIndex outputTextureDI;
        float2 screenPos;
        uint2 coords;
        uint level;
        float errWorld;
    };

    struct ObjectOutlineConstants
    {
        BufferUniformIndex SceneDI;         // SceneConstants
        uint InstanceIndex;
        uint MeshIndex;
        float ThicknessPx;
        float4 Color;
        float ViewportHeight;
    };
}

#endif // __SHADERS_INTEROP_RENDERRESOURCES_H__