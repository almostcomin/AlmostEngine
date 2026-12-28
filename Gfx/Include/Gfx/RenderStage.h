#pragma once

#include "Core/Math/glm_config.h"
#include "Core/Memory.h"
#include <string>
#include <optional>
#include "RHI/ResourceState.h"
#include "RHI/TypeForwards.h"
#include "Core/Math.h"
#include "Gfx/RenderStageType.h"
#include "Gfx/MeshPassProcessor.h"   // MeshPassProcessor::RenderStats

namespace alm::rhi
{
	class IFramebuffer;
}

namespace alm::gfx
{
	class RenderGraphBuilder;
	class Scene;
	class Camera;
	class RenderGraph;
	class DeviceManager;
}

namespace alm::gfx
{

class RenderStage
{
	friend class RenderView;
	friend class RenderGraph;

	struct TextureDeclaration
	{
		std::string id;
		rhi::ResourceState inputState;
		rhi::ResourceState outputState;
	};

public:

	virtual ~RenderStage() = default;

	RenderView* GetRenderView() const;
	Camera* GetCamera() const;
	Scene* GetScene() const;
	DeviceManager* GetDeviceManager() const;

	bool IsEnabled() const { return m_Enabled; }
	bool IsAttached() const { return m_Attached; }

	void SetEnabled(bool b);

	// Debug bypass: when set, the stage skips its rendering entirely (its output is
	// produced by another stage, e.g. the MaterialChannel debug stage).
	void SetBypassed(bool b) { m_Bypassed = b; }
	bool IsBypassed() const { return m_Bypassed; }

	virtual RenderStageTypeID GetType() const = 0;
	virtual const char* GetDebugName() const = 0;

	// Pass stages return the workload they submit, summed from the per-bucket culling
	// stats over their own domains (a valid result, all zeros, when the stage is disabled
	// in any way). Default: not a pass stage -> nullopt.
	virtual std::optional<MeshPassProcessor::RenderStats> GetRenderedStats(const interop::CullingStats*) const
	{
		return std::nullopt;
	}

protected:

	alm::weak<RenderGraph> m_RenderGraph;

	virtual void Setup(RenderGraphBuilder& builder) = 0;

	virtual void Render(alm::rhi::CommandListHandle commandList) = 0;
	virtual void OnAttached() {};
	virtual void OnDetached() {};
	virtual void OnBackbufferResize() {};
	virtual void OnSceneChanged() {};
	virtual void OnEnabled() {};
	virtual void OnDisabled() {};

	void Attach(RenderGraph* renderGraph);
	void Detach();

private:

	bool m_Attached = false;
	bool m_Enabled = true;
	bool m_Bypassed = false;
};
}