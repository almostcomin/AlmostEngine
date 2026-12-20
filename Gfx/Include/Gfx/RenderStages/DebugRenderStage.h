#pragma once

#include "Core/Memory.h"
#include "Gfx/RenderStage.h"
#include "RHI/PipelineState.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Framebuffer.h"
#include "Gfx/RenderGraphTypes.h"
#include "Gfx/RenderStageFactory.h"
#include "Gfx/SceneFlags.h"
#include "Interop/RenderResources.h"

#include <vector>

namespace alm::gfx
{
	class Scene;
	class SceneGraphNode;
};

namespace alm::gfx
{

class DebugRenderStage : public RenderStage
{
	REGISTER_RENDER_STAGE(DebugRenderStage)

public:

	DebugRenderStage() = default;

	void ShowRenderBBoxes(SceneContentType boundsType, bool b);
	void ShowHeightmapsBBoxes(bool b) { m_RenderHeightmapBBoxes = b; }
	void RenderHeightmapDebug(bool b) { m_HeightmapDebug = b; }

	// Draws the selection gizmo (wireframe shape) for the given node. Pass null to clear.
	// Only light and camera leaves produce geometry; other leaf types are ignored.
	void SetSelectedNode(const alm::weak<SceneGraphNode>& node) { m_SelectedNode = node; }

private:

	void Setup(RenderGraphBuilder& builder) override;
	void Render(alm::rhi::CommandListHandle commandList) override;
	void OnAttached() override;
	void OnDetached() override;
	void OnBackbufferResize() override;

	std::pair<rhi::BufferReadOnlyView, size_t> GetAABBOXBuffer(const Scene* scene, SceneContentType boundsType);
	std::pair<rhi::BufferReadOnlyView, size_t> FillBuffer(const std::vector<alm::aabox3f>& aabboxes);

	void CreateBBoxPSO();
	void CreateS2HPSO();
	void CreatemHeightmapResources();
	void CreateLinePSO();
	// Recreates the per-frame line vertex buffers when they do not exist yet
	void EnsureLineBuffers();
	// Writes the selection gizmo vertices to dst. Returns the vertex count.
	size_t BuildSelectionLines(alm::gfx::SceneGraphNode* node, interop::LineVertex* dst, size_t maxVertexCount);

	void RenderBBoxes(alm::rhi::CommandListHandle commandList);
	void RenderS2H(alm::rhi::CommandListHandle commandList);
	void RenderHeightmapDebug(alm::rhi::CommandListHandle commandList);
	void RenderSelectionLines(alm::rhi::CommandListHandle commandList);

private:

	RGTextureHandle m_TonemappedTexture;
	RGTextureHandle m_SceneDepthTexture;
	RGTextureHandle m_GBuffer2Texture;
	RGFramebufferHandle m_FB;

	struct
	{
		rhi::GraphicsPipelineStateOwner PSO;
		rhi::ShaderOwner VS;
		rhi::ShaderOwner PS;
	} m_BBoxRenderResources;

	struct
	{
		rhi::ComputePipelineStateOwner PSO;
		rhi::ShaderOwner CS;
	} m_S2HRenderResources;

	struct
	{
		rhi::ComputePipelineStateOwner PSO;
		rhi::ShaderOwner CS;
	} m_HeightmapResources;

	std::array<bool, (int)SceneContentType::_Size> m_RenderBBoxes;
	bool m_RenderHeightmapBBoxes = false;

	bool m_HeightmapDebug = false;

	struct
	{
		rhi::GraphicsPipelineStateOwner PSO;
		rhi::ShaderOwner VS;
		rhi::ShaderOwner PS;
	} m_LineRenderResources;

	// Persistent upload buffers, one per frame in flight, mapped and refilled every frame
	std::vector<rhi::BufferOwner> m_FrameLineVertexBuffers;
	size_t m_LineBufferSizeBytes = 0;

	alm::weak<SceneGraphNode> m_SelectedNode;
};

} // namespace st::gfx