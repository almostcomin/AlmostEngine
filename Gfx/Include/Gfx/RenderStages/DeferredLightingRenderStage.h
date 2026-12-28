#pragma once

#include "Gfx/RenderStage.h"
#include "RHI/PipelineState.h"
#include "Gfx/RenderGraphTypes.h"
#include "Gfx/RenderStageFactory.h"
#include "Gfx/DebugMaterialChannel.h"

namespace alm::gfx
{

class DeferredLightingRenderStage : public RenderStage
{
	REGISTER_RENDER_STAGE(DeferredLightingRenderStage)

public:

	DeferredLightingRenderStage();
	~DeferredLightingRenderStage();

	void SetMaterialChannel(DebugMaterialChannel v) { m_MaterialChannel = v; }
	void ShowSSAO(bool b) { m_ShowSSAO = b; }
	void ShowShadowmap(bool b) { m_ShowShadowmap = b; }
	
	bool GetShowShadowmap() const { return m_ShowShadowmap; }

private:

	void Setup(RenderGraphBuilder& builder) override;
	void Render(alm::rhi::CommandListHandle commandList) override;
	void OnAttached() override;
	void OnDetached() override;
	void OnBackbufferResize() override;

private:

	RGTextureHandle m_SceneColorTexture;
	RGTextureHandle m_SceneDepthTexture;
	RGTextureHandle m_ShadowmapTexture;
	RGTextureHandle m_CloudsShadowmapTexture;
	RGTextureHandle m_GBuffer0Texture;
	RGTextureHandle m_GBuffer1Texture;
	RGTextureHandle m_GBuffer2Texture;
	RGTextureHandle m_GBuffer3Texture;
	RGTextureHandle m_AmbientOcclusionTexture;

	alm::rhi::ShaderOwner m_PS;
	alm::rhi::ShaderOwner m_PS_Debug;
	alm::rhi::FramebufferOwner m_FB;
	alm::rhi::GraphicsPipelineStateOwner m_PSO;
	alm::rhi::GraphicsPipelineStateOwner m_PSO_Debug;

	DebugMaterialChannel m_MaterialChannel = DebugMaterialChannel::Disabled;
	bool m_ShowSSAO = false;
	bool m_ShowShadowmap = false;

};

} // namespace st::gfx