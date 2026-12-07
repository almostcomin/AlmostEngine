#pragma once

#include "Gfx/RenderStage.h"
#include "Gfx/RenderGraphBuilder.h"
#include "Gfx/RenderStageFactory.h"

namespace alm::gfx
{

class ToneMappingRenderStage : public RenderStage
{
	REGISTER_RENDER_STAGE(ToneMappingRenderStage)

public:

	ToneMappingRenderStage();

	void SetTonemappingEnabled(bool v) { m_TonemappingEnabled = v; }

private:

	void Setup(RenderGraphBuilder& builder) override;
	void Render(alm::rhi::CommandListHandle commandList) override;
	void OnAttached() override;
	void OnDetached() override;
	void OnBackbufferResize() override;

	// Picks the ODT variant (SDR or HDR peak) from the current display capabilities
	void UpdateODTMode();

private:

	RGTextureHandle m_ToneMappedTexture;
	RGTextureHandle m_BloomResultTexture;
	RGTextureHandle m_ExposureRatioTexture;

	rhi::ShaderOwner m_TonemappingShader[4];          // ODT_MODE 0..3 variants
	rhi::ComputePipelineStateOwner m_TonemappingPSO[4];

	uint32_t m_ODTMode = 0;

	bool m_TonemappingEnabled = true;
};

} // namespace st::gfx