#pragma once

#include "Gfx/RenderStage.h"
#include "Gfx/RenderGraphBuilder.h"
#include "Gfx/RenderStageFactory.h"

namespace alm::gfx
{

class ExposureRenderStage : public RenderStage
{
	REGISTER_RENDER_STAGE(ExposureRenderStage)

public:

	enum class Mode
	{
		Manual,
		Auto
	};

	static constexpr int c_NumHistogramBins = 256;

	struct Stats
	{
		float minLuminance;
		float maxLuminance;
		float avgLuminance;
		float avgBin;
		float totalPixels;
	};

public:

	ExposureRenderStage();

	Mode GetMode() const { return m_Mode; }
	void SetMode(Mode m) { m_Mode = m; }

	float GetEV100() const { return m_EV100; }
	void SetEV100(float f) { m_EV100 = f; }

	float GetMinLogLuminance() const { return m_MinLogLuminance; }
	float GetLogLuminanceRange() const { return m_LogLuminanceRange; }

	void SetMinLogLuminance(float v) { m_MinLogLuminance = v; }
	void SetLogLuminanceRange(float v) { m_LogLuminanceRange = v; }

	void SetAdaptationUpSpeed(float v) { m_AdaptationUpSpeed = v; }
	void SetAdaptationDownSpeed(float v) { m_AdaptationDownSpeed = v; }

	float GetAdaptationUpSpeed() { return m_AdaptationUpSpeed; }
	float GetAdaptationDownSpeed() { return m_AdaptationDownSpeed; }

	void SetMiddleGray(float v) { m_MiddleGray = v; }
	float GetMiddleGray() const { return m_MiddleGray; }

	const Stats& GetStats();

private:

	void Setup(RenderGraphBuilder& builder) override;
	void Render(alm::rhi::CommandListHandle commandList) override;
	void OnAttached() override;
	void OnDetached() override;

private:

	Mode m_Mode = Mode::Auto;
	
	// EV100 (ISO-100): scene middle gray targets L = 0.125 * 2^EV100 nits (Sunny-16 rule)
	float m_EV100 = 15.f;

	RGBufferHandle m_LuminanceHistogramBuffer;
	RGTextureHandle m_LuminanceAverageTexture;
	RGTextureHandle m_SceneColorTexture;
	RGTextureHandle m_ExposureRatioTexture;

	rhi::TextureOwner m_ExposureTexture[2];
	int m_ExposureTextureIndex = -1;

	rhi::ShaderOwner m_BuildHistogramCS;
	rhi::ComputePipelineStateOwner m_BuildHistogramPSO;

	rhi::ShaderOwner m_ComputeExposureCS;
	rhi::ComputePipelineStateOwner m_ComputeExposurePSO;

	float m_MinLogLuminance;
	float m_LogLuminanceRange;

	float m_AdaptationUpSpeed = 2.f;
	float m_AdaptationDownSpeed = 1.5f;

	float m_MiddleGray = 0.18f;

	rhi::BufferOwner m_StatsBuffer;
	rhi::BufferOwner m_StatsBufferReadBack;

	Stats m_Stats = {};
	uint64_t m_StatsFrameIdx = 0ull;
};

} // namespace alm::gfx