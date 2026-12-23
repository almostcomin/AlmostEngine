#pragma once

#include "RHI/BlendState.h"
#include "RHI/RasterizerState.h"
#include "RHI/DepthStencilState.h"
#include "RHI/PipelineState.h"
#include "RHI/CommandList.h"
#include "RHI/Raytracing.h"
#include "RHI/dx12/d3d12_headers.h"

namespace alm::rhi::dx12
{
	D3D12_BLEND_DESC GetBlendDesc(const alm::rhi::BlendState& desc);
	D3D12_RASTERIZER_DESC GetRasterizerState(const alm::rhi::RasterizerState& rasterizerState);
	D3D12_DEPTH_STENCIL_DESC GetDepthStencilState(const alm::rhi::DepthStencilState& rasterizerState);
	D3D12_PRIMITIVE_TOPOLOGY_TYPE GetPrimitiveType(alm::rhi::PrimitiveTopology primTopo);
	D3D12_PRIMITIVE_TOPOLOGY GetPrimitiveTopology(alm::rhi::PrimitiveTopology primTopo, uint32_t controlPoints);
	D3D12_RENDER_PASS_BEGINNING_ACCESS GetRenderPassBeginningAccess(alm::rhi::RenderPassOp::LoadOp op, const ClearValue& clearValue, Format format);
	D3D12_RENDER_PASS_ENDING_ACCESS GetRenderPassEngindAccess(alm::rhi::RenderPassOp::StoreOp op);

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS MapASBuildFlags(RaytracingASBuildDesc::ASFlags flags);
	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS BuildD3d12ASInputs(
		const alm::rhi::RaytracingASBuildDesc& desc, std::vector<D3D12_RAYTRACING_GEOMETRY_DESC>& out_geometryDescs);

	void WaitForFence(ID3D12Fence* fence, uint64_t value, HANDLE event);

} // namespace st::rpai::dx12