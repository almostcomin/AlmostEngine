#include "RHI/RHI_PCH.h"
#include "RHI/dx12/PipelineState.h"

alm::rhi::dx12::RaytracingPipelineState::RaytracingPipelineState(
	ComPtr<ID3D12StateObject> stateObject, const RaytracingPipelineStateDesc& desc, Device* device, const std::string& debugName) :
	IRaytracingPipelineState{ device, debugName },
	m_StateObject{ stateObject },
	m_Desc{ desc }
{
	HRESULT hr = m_StateObject.As(m_StateObjectProperties);
	assert(SUCCEEDED(hr) && "Failed to query ID3D12StateObjectProperties from ID3D12StateObject");
}

void* alm::rhi::dx12::RaytracingPipelineState::GetShaderIdentifier(const std::string& exportName) const
{
	if (!m_StateObjectProperties)
	{
		LOG_ERROR("State object properties not initialized for raytracing pipeline state");
		return nullptr;
	}

	std::wstring wideExportName = ToWide(exportName.data());
	return m_StateObjectProperties->GetShaderIdentifier(wideExportName.c_str());
}

void alm::rhi::dx12::RaytracingPipelineState::Release(Device* device) 
{ 
	m_StateObjectProperties.Reset();
	m_StateObject.Reset(); 
}