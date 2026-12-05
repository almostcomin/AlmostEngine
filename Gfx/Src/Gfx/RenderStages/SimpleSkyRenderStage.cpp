#include "Gfx/GfxPCH.h"
#include "Gfx/RenderStages/SimpleSkyRenderStage.h"
#include "Gfx/RenderGraphBuilder.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/ShaderFactory.h"
#include "Gfx/CommonResources.h"
#include "Gfx/RenderView.h"
#include "Gfx/Scene.h"
#include "Gfx/Camera.h"
#include "Gfx/AtmosphereConfig.h"
#include "Gfx/SceneLights.h"
#include "Interop/RenderResources.h"
#include "RHI/Device.h"

void alm::gfx::SimpleSkyRenderStage::Setup(RenderGraphBuilder& builder)
{
	m_SceneColorTexture = builder.GetTextureHandle("SceneColor");
	m_SceneDepthTexture = builder.GetTextureHandle("SceneDepth");

	m_FB = builder.RequestFramebuffer({ m_SceneColorTexture }, m_SceneDepthTexture, "SimpleSkyFB");

	builder.AddTextureDependency(m_SceneColorTexture, RenderGraph::AccessMode::Write, rhi::ResourceState::RENDERTARGET, rhi::ResourceState::RENDERTARGET);
	builder.AddTextureDependency(m_SceneDepthTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::DEPTHSTENCIL, rhi::ResourceState::DEPTHSTENCIL);
}

void alm::gfx::SimpleSkyRenderStage::Render(alm::rhi::CommandListHandle commandList)
{
	auto scene = GetScene();
	if (!scene)
		return;
	const auto* atmos = scene->GetAtmosphereConfig();
	if (!atmos->SunLightAvailable())
		return;
	const auto& sun = scene->GetAtmosphereConfig()->Sun;

	commandList->BeginRenderPass(
		m_RenderGraph->GetFrameBuffer(m_FB).get(),
		{ rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Load, rhi::RenderPassOp::StoreOp::Store } },
		rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Load, rhi::RenderPassOp::StoreOp::Store },
		{}, rhi::RenderPassFlags::None);

	commandList->SetPipelineState(m_PSO.get());

	interop::SimpleSkyData* skyData = (interop::SimpleSkyData*)m_ShaderCB.Map();
	{
		float lightAngularSize = glm::radians(glm::clamp(sun->GetAngularSizeDeg(), 0.1f, 90.f));
		float lightSolidAngle = 4.f * PI * square(sinf(lightAngularSize * 0.5f));
		float discRadiance = sun->GetIlluminance() / lightSolidAngle;
		if (m_Params.maxDiscRadiance > 0.f)
			discRadiance = std::min(discRadiance, m_Params.maxDiscRadiance);

		skyData->directionToLight = -sun->GetDirection();
		skyData->angularSizeOfLight = lightAngularSize;
		skyData->discColor = discRadiance * sun->GetColor();
		skyData->glowSize = glm::radians(glm::clamp(m_Params.glowSize, 0.f, 90.f));
		skyData->skyColor = m_Params.skyColor * m_Params.brightness * sun->GetIlluminance();
		skyData->glowIntensity = glm::clamp(m_Params.glowIntensity, 0.f, 1.f);
		skyData->horizonColor = m_Params.horizonColor * m_Params.brightness * sun->GetIlluminance();
		skyData->horizonSize = glm::radians(glm::clamp(m_Params.horizonSize, 0.f, 90.f));
		skyData->groundColor = m_Params.groundColor * m_Params.brightness * sun->GetIlluminance();
		skyData->glowSharpness = glm::clamp(m_Params.glowSharpness, 1.f, 10.f);
		skyData->directionUp = glm::normalize(m_Params.directionUp);
		skyData->resolution = float2(
			m_RenderGraph->GetFrameBuffer(m_FB)->GetFramebufferInfo().width,
			m_RenderGraph->GetFrameBuffer(m_FB)->GetFramebufferInfo().height);
		skyData->aspect = skyData->resolution.x / skyData->resolution.y;
	}
	m_ShaderCB.Unmap();

	interop::SimpleSkyConstants shaderConstants;
	shaderConstants.matClipToTranslatedWorld = GetCamera()->GetClipToTranslatedWorldMatrix();
	shaderConstants.exposureFactorTextureDI = GetRenderView()->GetPrevExposureSampledView();
	shaderConstants.skyDataDI = m_ShaderCB.GetUniformView();

	commandList->PushGraphicsConstants(0, shaderConstants);

	commandList->Draw(3);

	commandList->EndRenderPass();
}

void alm::gfx::SimpleSkyRenderStage::OnAttached()
{
	auto* deviceManager = m_RenderGraph->GetDeviceManager();
	auto* device = deviceManager->GetDevice();
	auto* commonResources = deviceManager->GetCommonResources();
	auto* shaderFactory = deviceManager->GetShaderFactory();

	m_PS = shaderFactory->LoadShader("SimpleSky_ps", rhi::ShaderType::Pixel);

	{
		rhi::DepthStencilState depthStencilState{
			.depthTestEnable = true,
			.depthFunc = rhi::ComparisonFunc::GreaterEqual };

		rhi::GraphicsPipelineStateDesc psoDesc{
			.VS = commonResources->GetBlitVS(),
			.PS = m_PS.get_weak(),
			.depthStencilState = depthStencilState };

		m_PSO = device->CreateGraphicsPipelineState(psoDesc, m_RenderGraph->GetFrameBuffer(m_FB)->GetFramebufferInfo(), "SimpleSkyRenderStage");
	}

	m_ShaderCB.InitUniformBuffer(sizeof(interop::SimpleSkyData), deviceManager, "SimpleSkyData");
}

void alm::gfx::SimpleSkyRenderStage::OnDetached()
{
	m_ShaderCB.Release();
	m_PSO.reset();
	m_PS.reset();
}