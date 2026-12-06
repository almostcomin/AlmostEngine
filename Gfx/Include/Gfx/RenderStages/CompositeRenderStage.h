#pragma once

#include "Gfx/RenderStage.h"
#include "RHI/Texture.h"
#include "RHI/PipelineState.h"
#include "Gfx/RenderGraphTypes.h"
#include "Gfx/RenderStageFactory.h"

namespace alm::gfx
{

class CompositeRenderStage : public RenderStage
{
	REGISTER_RENDER_STAGE(CompositeRenderStage)

public:

	CompositeRenderStage() = default;

private:

	RGTextureHandle m_ToneMappedTexture;
	RGTextureHandle m_ImGuiTexture;

	rhi::ShaderOwner m_PS;
	rhi::GraphicsPipelineStateOwner m_PSO;

	void Setup(RenderGraphBuilder& builder) override;
	void Render(alm::rhi::CommandListHandle commandList) override;
	void OnAttached() override;
	void OnDetached() override;
	void OnBackbufferResize() override;
};

} // namespace st::gfx