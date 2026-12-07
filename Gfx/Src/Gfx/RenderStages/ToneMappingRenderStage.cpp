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
		commandList->SetPipelineState(m_TonemappingPSO.get());

		// The paper white, normalized to the fixed 203 nits reference white (BT.2408):
		// creative white exposure offset for ACES, physical anchor for GT7
		const float paperWhite = displaySettings->GetPaperWhiteNits();

		interop::TonemapConstants shaderConstants;
		shaderConstants.InputColorTextureDI = inputTexture->GetSampledView();
		shaderConstants.InputExposureRatioTextureDI = exposureRatioTexture->GetSampledView();
		shaderConstants.OutputTextureDI = outputTexture->GetStorageView();
		shaderConstants.TextureDims = uint2{ width, height };
		shaderConstants.PaperWhiteScale = paperWhite / 203.0f;

		commandList->PushComputeConstants(0, shaderConstants);
		commandList->Dispatch(DivRoundUp(width, 16u), DivRoundUp(height, 16u), 1);

		commandList->EndMarker();
	}
}

void alm::gfx::ToneMappingRenderStage::OnAttached()
{
	UpdateODTMode();
	RecreateTonemappingPSO();
}

void alm::gfx::ToneMappingRenderStage::UpdateODTMode()
{
	DisplaySettings* displaySettings = GetDeviceManager()->GetDisplaySettings();

	uint32_t odtMode = 0;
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

		odtMode = bestIdx + 1;
	}

	if (odtMode != m_ODTMode)
	{
		m_ODTMode = odtMode;
		RecreateTonemappingPSO();
	}
}

void alm::gfx::ToneMappingRenderStage::RecreateTonemappingPSO()
{
	DeviceManager* deviceManager = GetDeviceManager();
	rhi::Device* device = deviceManager->GetDevice();

	// Load the new variant and create its PSO first, so a failure keeps the current one
	auto shader = deviceManager->GetShaderFactory()->LoadShader("ToneMapping_cs", rhi::ShaderType::Compute,
		{ std::format("ODT_MODE={}", m_ODTMode), std::format("TONEMAPPER={}", (uint32_t)m_Tonemapper) });
	if (!shader)
		return;

	auto pso = device->CreateComputePipelineState(rhi::ComputePipelineStateDesc{ shader.get_weak() },
		std::format("Tonemapping_{}_ODT{}_PSO", m_Tonemapper == Tonemapper::ACES ? "ACES" : "GT7", m_ODTMode));
	if (!pso)
		return;

	if (m_TonemappingPSO)
		device->ReleaseQueued(std::move(m_TonemappingPSO));
	if (m_TonemappingShader)
		device->ReleaseQueued(std::move(m_TonemappingShader));

	m_TonemappingShader = std::move(shader);
	m_TonemappingPSO = std::move(pso);
}

void alm::gfx::ToneMappingRenderStage::SetTonemapper(Tonemapper t)
{
	if (t != m_Tonemapper)
	{
		m_Tonemapper = t;
		RecreateTonemappingPSO();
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
	DeviceManager* deviceManager = GetDeviceManager();
	rhi::Device* device = deviceManager->GetDevice();

	if (m_TonemappingPSO)
		device->ReleaseQueued(std::move(m_TonemappingPSO));
	if (m_TonemappingShader)
		device->ReleaseQueued(std::move(m_TonemappingShader));
}
