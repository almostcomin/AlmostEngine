#include "Gfx/GfxPCH.h"
#include "Gfx/RenderStages/ToneMappingRenderStage.h"
#include "Gfx/RenderView.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/ShaderFactory.h"
#include "Gfx/CommonResources.h"
#include "RHI/Device.h"
#include "Interop/RenderResources.h"

alm::gfx::ToneMappingRenderStage::ToneMappingRenderStage()
{}

void alm::gfx::ToneMappingRenderStage::Setup(RenderGraphBuilder& builder)
{
	// Create resources
	{
		m_ToneMappedTexture = builder.CreateTexture("ToneMapped", RenderGraph::TextureResourceType::RenderTarget,
			1, RenderGraph::SizeSpace::SceneViewport, 1, rhi::Format::RGBA16_FLOAT, true);
		m_BloomResultTexture = builder.GetTextureHandle("BloomResult");
		m_ExposureRatioTexture = builder.GetTextureHandle("ExposureRatio");
	}

	// Request resources access
	{
		builder.AddTextureDependency(m_BloomResultTexture, RenderGraph::AccessMode::Read,
			rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
		builder.AddTextureDependency(m_ToneMappedTexture, RenderGraph::AccessMode::Write,
			rhi::ResourceState::UNORDERED_ACCESS, rhi::ResourceState::UNORDERED_ACCESS);
		builder.AddTextureDependency(m_ExposureRatioTexture, RenderGraph::AccessMode::Read,
			rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	}
}

void alm::gfx::ToneMappingRenderStage::Render(alm::rhi::CommandListHandle commandList)
{
	DeviceManager* deviceManager = GetDeviceManager();
	DisplaySettings* displaySettings = deviceManager->GetDisplaySettings();
	CommonResources* commonResources = deviceManager->GetCommonResources();

	alm::rhi::TextureHandle inputTexture = m_RenderGraph->GetTexture(m_BloomResultTexture);
	alm::rhi::TextureHandle exposureRatioTexture = m_RenderGraph->GetTexture(m_ExposureRatioTexture);
	alm::rhi::TextureHandle outputTexture = m_RenderGraph->GetTexture(m_ToneMappedTexture);
	const uint32_t width = outputTexture->GetDesc().width;
	const uint32_t height = outputTexture->GetDesc().height;
	assert(width == inputTexture->GetDesc().width);
	assert(height == inputTexture->GetDesc().height);
	
	if (!m_TonemappingEnabled)
	{
		commandList->SetPipelineState(commonResources->GetBlitComputePSO().get());
		
		interop::BlitComputeConstants shaderConstants;
		shaderConstants.srcTextureDI = inputTexture->GetSampledView();
		shaderConstants.dstTextureDI = outputTexture->GetStorageView();
		shaderConstants.viewBegin = float2{ 0, 0 };
		shaderConstants.viewEnd = float2{ width, height };
		commandList->PushComputeConstants(0, shaderConstants);

		commandList->Dispatch(DivRoundUp(width, 16u), DivRoundUp(height, 16u), 1);
	}
	else
	{
		const bool hdr = m_ODTMode != 0;
		commandList->BeginMarker(hdr ? "Tonemapping HDR" : "Tonemapping SDR");
		commandList->SetPipelineState(m_TonemappingPSO[m_ODTMode].get());

		// The paper white acts as a creative white exposure trim for the HDR paths: the ACES
		// ODTs anchor mid gray at 10 nits, we anchor it at 18% of the paper white instead
		// (36.5 nits with the 203 default), matching the engine's SDR brightness convention
		const float paperWhite = displaySettings->GetPaperWhiteNits();

		interop::TonemapConstants shaderConstants;
		shaderConstants.InputColorTextureDI = inputTexture->GetSampledView();
		shaderConstants.InputExposureRatioTextureDI = exposureRatioTexture->GetSampledView();
		shaderConstants.OutputTextureDI = outputTexture->GetStorageView();
		shaderConstants.TextureDims = uint2{ width, height };
		shaderConstants.CreativeWhiteScale = paperWhite * 0.18f / 10.0f;

		commandList->PushComputeConstants(0, shaderConstants);
		commandList->Dispatch(DivRoundUp(width, 16u), DivRoundUp(height, 16u), 1);

		commandList->EndMarker();
	}
}

void alm::gfx::ToneMappingRenderStage::OnAttached()
{
	DeviceManager* deviceManager = GetDeviceManager();
	alm::gfx::ShaderFactory* shaderFactory = deviceManager->GetShaderFactory();
	rhi::Device* device = deviceManager->GetDevice();

	// Load shaders
	{
		for (uint32_t i = 0; i < 4; ++i)
		{
			m_TonemappingShader[i] = shaderFactory->LoadShader("ToneMapping_cs", rhi::ShaderType::Compute,
				{ std::format("ODT_MODE={}", i) });
		}
	}

	// Create PSOs
	{
		static constexpr const char* psoNames[4] = { 
			"TonemappingSDR_PSO",
			"Tonemapping1000Nits_PSO",
			"Tonemapping2000Nits_PSO",
			"Tonemapping4000Nits_PSO" };

		for (uint32_t i = 0; i < 4; ++i)
		{
			m_TonemappingPSO[i] = device->CreateComputePipelineState(
				rhi::ComputePipelineStateDesc{ m_TonemappingShader[i].get_weak() }, psoNames[i]);
		}
	}

	UpdateODTMode();
}

void alm::gfx::ToneMappingRenderStage::UpdateODTMode()
{
	DisplaySettings* displaySettings = GetDeviceManager()->GetDisplaySettings();
	m_ODTMode = 0;

	if (displaySettings->GetColorSpace() != rhi::ColorSpace::SRGB)
	{
		// Pick the ACES HDR ODT variant (1000/2000/4000 nits) closest to the display's peak luminance
		const float displayMax = displaySettings->GetColorCaps().MaxLuminanceNits;
		constexpr float odtPeaks[3] = { 1000.0f, 2000.0f, 4000.0f };

		uint32_t bestIdx = 0;
		float bestDist = std::abs(odtPeaks[0] - displayMax);
		for (uint32_t i = 1; i < 3; ++i)
		{
			const float dist = std::abs(odtPeaks[i] - displayMax);
			if (dist < bestDist)
			{
				bestDist = dist;
				bestIdx = i;
			}
		}

		m_ODTMode = bestIdx + 1;
	}
}

void alm::gfx::ToneMappingRenderStage::OnBackbufferResize()
{
	// A backbuffer resize usually accompanies a window move between displays; the display
	// caps (and with them the ODT variant) may have changed
	UpdateODTMode();
}

void alm::gfx::ToneMappingRenderStage::OnDetached()
{
	for (uint32_t i = 0; i < 4; ++i)
	{
		m_TonemappingPSO[i] = nullptr;
		m_TonemappingShader[i] = nullptr;
	}
}
