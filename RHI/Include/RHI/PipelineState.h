#pragma once

#include "RHI/Resource.h"
#include "RHI/Shader.h"
#include "RHI/InputLayout.h"
#include "RHI/BlendState.h"
#include "RHI/RasterizerState.h"
#include "RHI/DepthStencilState.h"
#include "RHI/TypeForwards.h"
#include "RHI/Common.h"

namespace alm::rhi
{

struct GraphicsPipelineStateDesc
{
    ShaderHandle VS;
    ShaderHandle HS;
    ShaderHandle DS;
    ShaderHandle GS;
    ShaderHandle PS;

    BlendState blendState;
    DepthStencilState depthStencilState;
    RasterizerState rasterState;

    PrimitiveTopology primTopo = PrimitiveTopology::TriangleList;
    uint32_t patchControlPoints = 0;
};

struct ComputePipelineStateDesc
{
    ShaderHandle CS;
};

struct RaytracingHitGroupDesc
{
    std::string ExportName;

    ShaderHandle ClosestHitShader;
    ShaderHandle AnyHitShader;
    ShaderHandle IntersectionShader;
};

struct RaytracingShaderConfigDesc
{
    uint32_t MaxPayloadSize = 32;
    uint32_t MaxAttributeSize = 8;
};

struct RaytracingPipelineConfigDesc
{
    uint32_t MaxTraceRecursionDepth = 2;
};

struct RaytracingPipelineStateDesc
{
    ShaderHandle RayGenerationShader;
    std::vector<ShaderHandle> MissShaders;
    std::vector<ShaderHandle> CallableShaders;

	std::vector<RaytracingHitGroupDesc> HitGroups;

	RaytracingShaderConfigDesc ShaderConfig;
	RaytracingPipelineConfigDesc PipelineConfig;
};

class IGraphicsPipelineState : public IResource
{
public:
    virtual const GraphicsPipelineStateDesc& GetDesc() const = 0;
protected:
    IGraphicsPipelineState(Device* device, const std::string& debugName) : IResource{ device, debugName } {};
};

class IComputePipelineState : public IResource
{
protected:
    IComputePipelineState(Device* device, const std::string& debugName) : IResource{ device, debugName } {};
};

class IRaytracingPipelineState : public IResource
{
public:
    virtual const RaytracingPipelineStateDesc& GetDesc() const = 0;
protected:
    IRaytracingPipelineState(Device* device, const std::string& debugName) : IResource{ device, debugName } {};
};

} // namespace st::rhi