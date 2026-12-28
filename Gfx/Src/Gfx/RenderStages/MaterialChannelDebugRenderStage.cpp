#include "Gfx/GfxPCH.h"
#include "Gfx/RenderStages/MaterialChannelDebugRenderStage.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/RenderView.h"
#include "Gfx/Scene.h"
#include "Gfx/MeshInstance.h"
#include "RHI/Device.h"
#include "Gfx/CommonResources.h"
#include "Gfx/ShaderFactory.h"
#include "Gfx/RenderGraphBuilder.h"
#include "Interop/RenderResources.h"

alm::gfx::MaterialChannelDebugRenderStage::MaterialChannelDebugRenderStage() = default;

alm::gfx::MaterialChannelDebugRenderStage::~MaterialChannelDebugRenderStage() = default;

void alm::gfx::MaterialChannelDebugRenderStage::Setup(RenderGraphBuilder& builder)
{
	// Reference-only: SceneColor is owned by the active lighting stage. When this
	// stage is active it overwrites the lighting output (the lighting is bypassed).
	m_SceneColorTexture = builder.GetTextureHandle("SceneColor");
	m_SceneDepthTexture = builder.GetTextureHandle("SceneDepth");
	m_GBuffer0Texture = builder.GetTextureHandle("GBuffer0");
	m_GBuffer1Texture = builder.GetTextureHandle("GBuffer1");
	m_GBuffer2Texture = builder.GetTextureHandle("GBuffer2");
	m_GBuffer3Texture = builder.GetTextureHandle("GBuffer3");
	m_AmbientOcclusionTexture = builder.GetTextureHandle("AmbientOcclusion");
	// Only present in the raster path (the ShadowmapRenderStage does not exist in RT mode)
	m_ShadowmapTexture = builder.GetTextureHandle("Shadowmap");

	builder.AddTextureDependency(m_SceneColorTexture, RenderGraph::AccessMode::Write, rhi::ResourceState::RENDERTARGET, rhi::ResourceState::RENDERTARGET);
	builder.AddTextureDependency(m_SceneDepthTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer0Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer1Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer2Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer3Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_AmbientOcclusionTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	if (m_ShadowmapTexture.IsValid())
	{
		builder.AddTextureDependency(m_ShadowmapTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	}
}

void alm::gfx::MaterialChannelDebugRenderStage::Render(alm::rhi::CommandListHandle commandList)
{
	if (m_Channel == DebugMaterialChannel::Disabled || !GetScene())
		return;

	commandList->BeginRenderPass(
		m_FB.get(),
		{ rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Clear, rhi::RenderPassOp::StoreOp::Store, rhi::ClearValue::ColorBlack() }},
		{},
		{},
		rhi::RenderPassFlags::None);

	commandList->SetPipelineState(m_PSO.get());
	commandList->SetViewport(rhi::ViewportState().AddViewportAndScissorRect({
		(float)m_FB->GetFramebufferInfo().width, (float)m_FB->GetFramebufferInfo().height }));

	interop::MaterialChannelDebugConstants shaderConstants;
	shaderConstants.SceneConstantsDI = GetRenderView()->GetSceneBufferUniformView();
	shaderConstants.SceneDepthDI = m_RenderGraph->GetTextureSampledView(m_SceneDepthTexture);
	shaderConstants.GBuffer0DI = m_RenderGraph->GetTextureSampledView(m_GBuffer0Texture);
	shaderConstants.GBuffer1DI = m_RenderGraph->GetTextureSampledView(m_GBuffer1Texture);
	shaderConstants.GBuffer2DI = m_RenderGraph->GetTextureSampledView(m_GBuffer2Texture);
	shaderConstants.GBuffer3DI = m_RenderGraph->GetTextureSampledView(m_GBuffer3Texture);
	shaderConstants.SSAO_DI = m_RenderGraph->GetTextureSampledView(m_AmbientOcclusionTexture);

	// Shadow source per lighting path: shadowmap (raster) or TLAS (ray tracing)
	alm::rhi::TextureHandle shadowmapTex = GetRenderView()->IsShadowmapValid() ?
		m_RenderGraph->GetTexture(m_ShadowmapTexture) : rhi::TextureHandle{};
	float2 shadowMapResolution = { 0.f, 0.f };
	rhi::TextureSampledView shadowmapSampled = {};
	if (shadowmapTex)
	{
		shadowMapResolution = { (float)shadowmapTex->GetDesc().width, (float)shadowmapTex->GetDesc().height };
		shadowmapSampled = shadowmapTex->GetSampledView();
	}
	shaderConstants.ShadowmapDI = shadowmapSampled;
	shaderConstants.oneOverShadowmapResolution = shadowmapTex ? 1.f / shadowMapResolution : float2{ 0.f, 0.f };

	GpuSceneBuffers* gpuSceneBuffers = GetDeviceManager()->GetGpuSceneBuffers();
	shaderConstants.TLAS_DI = gpuSceneBuffers->GetTLASBufferView(GetScene()->GetGpuSceneBuffersHandle());
	shaderConstants.MaterialChannel = (uint)m_Channel;

	commandList->PushGraphicsConstants(0, shaderConstants);
	commandList->Draw(3);

	commandList->EndRenderPass();
}

void alm::gfx::MaterialChannelDebugRenderStage::OnAttached()
{
	alm::gfx::DeviceManager* deviceManager = GetDeviceManager();
	alm::gfx::CommonResources* commonResources = deviceManager->GetCommonResources();
	alm::gfx::ShaderFactory* shaderFactory = deviceManager->GetShaderFactory();
	rhi::Device* device = deviceManager->GetDevice();

	// Create Framebuffer
	{
		auto fbDesc = rhi::FramebufferDesc()
			.AddColorAttachment(m_RenderGraph->GetTexture(m_SceneColorTexture));
		m_FB = device->CreateFramebuffer(fbDesc, "MaterialChannelDebugRenderStage");
	}

	// Load shader + PSO. The shadow-occlusion channel source is fixed per lighting
	// path: inline ray tracing under -gi, shadowmap PCF under the raster path.
	const bool rtPath = deviceManager->GlobalIlluminationEnabled();
	const std::vector<std::string> shadowVariant = { rtPath ? "RT_SHADOW" : "SHADOWMAP" };
	m_PS = shaderFactory->LoadShader("MaterialChannelDebug", rhi::ShaderType::Pixel, shadowVariant);
	m_PSO = commonResources->CreateFullscreenPassPSO(
		m_FB->GetFramebufferInfo(), m_PS.get_weak(), "MaterialChannelDebugRenderStage");
}

void alm::gfx::MaterialChannelDebugRenderStage::OnDetached()
{
	alm::rhi::Device* device = GetDeviceManager()->GetDevice();

	device->ReleaseQueued(std::move(m_FB));
	device->ReleaseQueued(std::move(m_PSO));
	device->ReleaseQueued(std::move(m_PS));
}

void alm::gfx::MaterialChannelDebugRenderStage::OnBackbufferResize()
{
	alm::gfx::CommonResources* commonResources = GetDeviceManager()->GetCommonResources();
	rhi::Device* device = GetDeviceManager()->GetDevice();

	// Re-create Framebuffer
	{
		auto fbDesc = rhi::FramebufferDesc()
			.AddColorAttachment(m_RenderGraph->GetTexture(m_SceneColorTexture));
		m_FB = device->CreateFramebuffer(fbDesc, "MaterialChannelDebugRenderStage");
	}

	// Re-create PSO
	m_PSO = commonResources->CreateFullscreenPassPSO(
		m_FB->GetFramebufferInfo(), m_PS.get_weak(), "MaterialChannelDebugRenderStage");
}
