#pragma once

#include "Gfx/RenderStage.h"
#include "RHI/PipelineState.h"
#include "Gfx/RenderGraphTypes.h"
#include "Gfx/RenderStageFactory.h"
#include "Gfx/DebugMaterialChannel.h"

namespace alm::gfx
{

class MaterialChannelDebugRenderStage : public RenderStage
{
	REGISTER_RENDER_STAGE(MaterialChannelDebugRenderStage)

public:

	MaterialChannelDebugRenderStage();
	~MaterialChannelDebugRenderStage();

	void SetChannel(DebugMaterialChannel v) { m_Channel = v; }

private:

	void Setup(RenderGraphBuilder& builder) override;
	void Render(alm::rhi::CommandListHandle commandList) override;
	void OnAttached() override;
	void OnDetached() override;
	void OnBackbufferResize() override;

private:

	RGTextureHandle m_SceneColorTexture;
	RGTextureHandle m_SceneDepthTexture;
	RGTextureHandle m_GBuffer0Texture;
	RGTextureHandle m_GBuffer1Texture;
	RGTextureHandle m_GBuffer2Texture;
	RGTextureHandle m_GBuffer3Texture;
	RGTextureHandle m_AmbientOcclusionTexture;
	RGTextureHandle m_ShadowmapTexture;

	alm::rhi::FramebufferOwner m_FB;
	alm::rhi::ShaderOwner m_PS;
	alm::rhi::GraphicsPipelineStateOwner m_PSO;

	DebugMaterialChannel m_Channel = DebugMaterialChannel::Disabled;
};

} // namespace alm::gfx
