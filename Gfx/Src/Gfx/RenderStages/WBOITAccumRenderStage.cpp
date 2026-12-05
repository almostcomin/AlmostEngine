#include "Gfx/GfxPCH.h"
#include "Gfx/RenderStages/WBOITAccumRenderStage.h"
#include "Gfx/RenderGraphBuilder.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/ShaderFactory.h"
#include "Gfx/RenderView.h"
#include "RHI/Device.h"
#include "Interop/RenderResources.h"

std::optional<alm::gfx::MeshPassProcessor::RenderStats>
alm::gfx::WBOITAccumRenderStage::GetRenderedStats(const interop::CullingStats* stats) const
{
	if (!IsEnabled())
		return {};   // disabled: valid stats, all zeros

	if (GetDeviceManager()->GPUDrivenEnabled())
	{
		assert(stats);
		return m_MeshPassProcessor.ComputeRenderedStats(*stats, false);
	}
	else
	{
		return m_LastRenderedStats;
	}
}

void alm::gfx::WBOITAccumRenderStage::Setup(RenderGraphBuilder& builder)
{
	m_AccumWOITTexture = builder.CreateColorTarget(
		"AccumWOIT", 1, RenderGraph::SizeSpace::SceneViewport, 1, rhi::Format::RGBA16_FLOAT);
	m_RevealageWOITTexture = builder.CreateColorTarget(
		"RevealageWOIT", 1, RenderGraph::SizeSpace::SceneViewport, 1, rhi::Format::R8_UNORM);

	m_SceneDepthTexture = builder.GetTextureHandle("SceneDepth");
	m_ShadowmapTexture = builder.GetTextureHandle("Shadowmap");
	m_AmbientOcclusionTexture = builder.GetTextureHandle("AmbientOcclusion");
	m_CloudsShadowmapTexture = builder.GetTextureHandle("CloudsShadowmap");

	builder.AddTextureDependency(m_AccumWOITTexture, RenderGraph::AccessMode::Write,
		rhi::ResourceState::RENDERTARGET, rhi::ResourceState::RENDERTARGET);
	builder.AddTextureDependency(m_RevealageWOITTexture, RenderGraph::AccessMode::Write,
		rhi::ResourceState::RENDERTARGET, rhi::ResourceState::RENDERTARGET);
	builder.AddTextureDependency(m_SceneDepthTexture, RenderGraph::AccessMode::Read,
		rhi::ResourceState::DEPTHSTENCIL, rhi::ResourceState::DEPTHSTENCIL);
	builder.AddTextureDependency(m_ShadowmapTexture, RenderGraph::AccessMode::Read,
		rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_AmbientOcclusionTexture, RenderGraph::AccessMode::Read,
		rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	if (m_CloudsShadowmapTexture.IsValid())
	{
		builder.AddTextureDependency(m_CloudsShadowmapTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	}

	if (GetDeviceManager()->GPUDrivenEnabled())
	{
		m_PayloadBuffer = builder.GetBufferHandle("PayloadBuffer");
		m_IndirectDrawArgsBuffer = builder.GetBufferHandle("IndirectDrawArgsBuffer");
		m_IndirectDrawCountsBuffer = builder.GetBufferHandle("IndirectDrawCountsBuffer");

		builder.AddBufferDependency(m_PayloadBuffer, RenderGraph::AccessMode::Read,
			rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
		builder.AddBufferDependency(m_IndirectDrawArgsBuffer, RenderGraph::AccessMode::Read,
			rhi::ResourceState::INDIRECT_ARGUMENT, rhi::ResourceState::INDIRECT_ARGUMENT);
		builder.AddBufferDependency(m_IndirectDrawCountsBuffer, RenderGraph::AccessMode::Read,
			rhi::ResourceState::INDIRECT_ARGUMENT, rhi::ResourceState::INDIRECT_ARGUMENT);
	}
}

void alm::gfx::WBOITAccumRenderStage::Render(alm::rhi::CommandListHandle commandList)
{
	auto scene = GetScene();
	if (!scene)
	{
		return;
	}
	auto* deviceManager = GetDeviceManager();

	float2 shadowMapResolution = { 0.f, 0.f };
	auto shadowmapTex = m_RenderGraph->GetTexture(m_ShadowmapTexture);
	if (shadowmapTex)
	{
		shadowMapResolution = { (float)shadowmapTex->GetDesc().width, (float)shadowmapTex->GetDesc().height };
	}

	commandList->BeginRenderPass(
		m_FB.get(),
		{
			rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Clear, rhi::RenderPassOp::StoreOp::Store, rhi::ClearValue::ColorBlack() },
			rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Clear, rhi::RenderPassOp::StoreOp::Store, rhi::ClearValue::Color(float4{1.f}) },
		},
		rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Load, rhi::RenderPassOp::StoreOp::Store, rhi::ClearValue::DepthZero() },
		{},
		rhi::RenderPassFlags::None);

	interop::WBOITAccumStageConstants shaderConstants;
	shaderConstants.sceneDI = GetRenderView()->GetSceneBufferUniformView();
	shaderConstants.shadowMapDI = GetRenderView()->IsShadowmapValid() ? 
		m_RenderGraph->GetTextureSampledView(m_ShadowmapTexture) : interop::TextureSampledViewIndex{};
	shaderConstants.oneOverShadowmapResolution = shadowmapTex ? 1.f / shadowMapResolution : float2{ 0.f, 0.f };
	shaderConstants.SSAO_DI = m_RenderGraph->GetTextureSampledView(m_AmbientOcclusionTexture);
	shaderConstants.CloudsShadowmapDI = m_CloudsShadowmapTexture.IsValid() ?
		m_RenderGraph->GetTextureSampledView(m_CloudsShadowmapTexture) : rhi::TextureSampledView{};
	shaderConstants.instancesDI = GetRenderView()->GetCameraVisiblityBufferROView();
	shaderConstants.payloadDI = m_RenderGraph->GetBufferReadOnlyView(m_PayloadBuffer);
	shaderConstants.exposureFactorTextureDI = GetRenderView()->GetPrevExposureSampledView();

	commandList->PushGraphicsConstants(0, shaderConstants);

	if (deviceManager->GPUDrivenEnabled())
	{
		MeshPassProcessor::IndirectDrawParams params{
			.ArgsBuffer = m_RenderGraph->GetBuffer(m_IndirectDrawArgsBuffer).get(),
			.CountsBuffer = m_RenderGraph->GetBuffer(m_IndirectDrawCountsBuffer).get(),
			.Buckets = deviceManager->GetGpuSceneBuffers()->GetBucketInfo(scene->GetGpuSceneBuffersHandle()),
			.Transients = deviceManager->GetGpuSceneBuffers()->GetTransientRecords(scene->GetGpuSceneBuffersHandle()) };

		m_MeshPassProcessor.DrawIndirect(params, commandList.get());
	}
	else
	{
		m_LastRenderedStats = m_MeshPassProcessor.DrawRenderSetInstanced(
			GetRenderView()->GetCameraVisibleSet(),
			commandList.get());
	}

	commandList->EndRenderPass();
}

void alm::gfx::WBOITAccumRenderStage::OnAttached()
{
	alm::gfx::DeviceManager* deviceManager = GetDeviceManager();
	rhi::Device* device = deviceManager->GetDevice();

	// Create Framebuffer
	{
		auto fbDesc = rhi::FramebufferDesc()
			.AddColorAttachment(m_RenderGraph->GetTexture(m_AccumWOITTexture))
			.AddColorAttachment(m_RenderGraph->GetTexture(m_RevealageWOITTexture))
			.SetDepthAttachment(m_RenderGraph->GetTexture(m_SceneDepthTexture));
		m_FB = device->CreateFramebuffer(fbDesc, "WBOITAccumRenderStage");
	}

	// Load shaders
	{
		alm::gfx::ShaderFactory* shaderFactory = deviceManager->GetShaderFactory();
		if (deviceManager->GPUDrivenEnabled())
		{
			m_VS = shaderFactory->LoadShader("WBOITAccumulation_vs", rhi::ShaderType::Vertex, { "GPU_CULL" });
		}
		else
		{
			m_VS = shaderFactory->LoadShader("WBOITAccumulation_vs", rhi::ShaderType::Vertex);
		}
		m_PS = shaderFactory->LoadShader("WBOITAccumulation_ps", rhi::ShaderType::Pixel);
	}

	// PSOs
	{
		alm::rhi::GraphicsPipelineStateDesc psoDesc;

		psoDesc.blendState = rhi::BlendState{
			.independentBlendEnable = true
		};

		psoDesc.blendState.renderTarget[0] = rhi::BlendState::RenderTargetBlendState{
			.blendEnable = true,
			.srcBlend = rhi::BlendFactor::One,
			.destBlend = rhi::BlendFactor::One,
			.blendOp = rhi::BlendOp::Add,
			.srcBlendAlpha = rhi::BlendFactor::One,
			.destBlendAlpha = rhi::BlendFactor::One,
			.blendOpAlpha = rhi::BlendOp::Add
		};
		psoDesc.blendState.renderTarget[1] = rhi::BlendState::RenderTargetBlendState{
			.blendEnable = true,
			.srcBlend = rhi::BlendFactor::Zero,
			.destBlend = rhi::BlendFactor::OneMinusSrcColor,
			.blendOp = rhi::BlendOp::Add
		};

		psoDesc.depthStencilState = rhi::DepthStencilState
		{
			.depthTestEnable = true,
			.depthWriteEnable = false,
			.depthFunc = rhi::ComparisonFunc::GreaterEqual
		};

		m_MeshPassProcessor.Init(psoDesc, m_FB->GetFramebufferInfo(), "WBOITAccumRenderStage", device);
		m_MeshPassProcessor.AddDomain(MaterialDomain::AlphaBlended, m_VS.get_weak(), m_PS.get_weak());
	}
}

void alm::gfx::WBOITAccumRenderStage::OnDetached()
{
	alm::rhi::Device* device = GetDeviceManager()->GetDevice();

	device->ReleaseQueued(std::move(m_FB));
	device->ReleaseQueued(std::move(m_VS));
	device->ReleaseQueued(std::move(m_PS));
	m_MeshPassProcessor = {};
}

void alm::gfx::WBOITAccumRenderStage::OnBackbufferResize()
{
	rhi::Device* device = GetDeviceManager()->GetDevice();

	// Recreate Framebuffer
	{
		auto fbDesc = rhi::FramebufferDesc()
			.AddColorAttachment(m_RenderGraph->GetTexture(m_AccumWOITTexture))
			.AddColorAttachment(m_RenderGraph->GetTexture(m_RevealageWOITTexture))
			.SetDepthAttachment(m_RenderGraph->GetTexture(m_SceneDepthTexture));
		m_FB = device->CreateFramebuffer(fbDesc, "WBOITAccumRenderStage");
	}

	m_MeshPassProcessor.OnFramebufferChanged(m_FB->GetFramebufferInfo());
}