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

	enum class Tonemapper
	{
		ACES,
		GT7
	};

	ToneMappingRenderStage();

	void SetTonemappingEnabled(bool v) { m_TonemappingEnabled = v; }

	void SetTonemapper(Tonemapper t);
	Tonemapper GetTonemapper() const { return m_Tonemapper; }

private:

	void Setup(RenderGraphBuilder& builder) override;
	void Render(alm::rhi::CommandListHandle commandList) override;
	void OnAttached() override;
	void OnDetached() override;
	void OnBackbufferResize() override;

	// Picks the ODT variant (SDR or HDR peak) from the current display capabilities,
	// recreating the tonemapping PSO if it changed
	void UpdateODTMode();

	// Loads the shader variant for the current (tonemapper, ODT mode) combination and
	// creates its PSO, releasing the previous ones deferred. Only one variant resident
	void RecreateTonemappingPSO();

private:

	RGTextureHandle m_ToneMappedTexture;
	RGTextureHandle m_BloomResultTexture;
	RGTextureHandle m_ExposureRatioTexture;

	rhi::ShaderOwner m_TonemappingShader;
	rhi::ComputePipelineStateOwner m_TonemappingPSO;

	Tonemapper m_Tonemapper = Tonemapper::ACES;
	uint32_t m_ODTMode = 0;

	bool m_TonemappingEnabled = true;
};

} // namespace alm::gfx
