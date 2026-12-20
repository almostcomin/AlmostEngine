#include "Gfx/GfxPCH.h"
#include "Gfx/RenderStages/DebugRenderStage.h"
#include "Gfx/RenderView.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/ShaderFactory.h"
#include "RHI/Device.h"
#include "Gfx/Scene.h"
#include "Gfx/SceneGraph.h"
#include "Gfx/SceneGraphNode.h"
#include "Gfx/SceneLights.h"
#include "Gfx/SceneCamera.h"
#include "Gfx/SceneHeightmap.h"
#include "Gfx/HeightmapInstance.h"
#include "Gfx/Heightmap.h"
#include "Gfx/RenderGraphBuilder.h"
#include "Gfx/Camera.h"
#include "Interop/RenderResources.h"

namespace
{
	// Worst-case vertex capacity of the selection gizmo line batch
	constexpr size_t kSelectionLineVertexCapacity = 4096;

	constexpr int kGizmoCircleSegments = 32;

	// Gizmo colors, following the editor conventions (yellow for lights)
	constexpr float4 kLightGizmoPrimary{ 0.906f, 0.937f, 0.f, 1.f };
	constexpr float4 kLightGizmoSecondary{ 0.906f, 0.937f, 0.f, 0.30f };

	// Directional light arrow dimensions (world units, fixed length)
	constexpr float kDirectionalGizmoLength = 2.f;
	constexpr float kDirectionalGizmoHeadSize = 0.3f;

	// Camera gizmo dimensions (world units)
	constexpr float4 kCameraGizmoPrimary{ 0.35f, 0.65f, 1.f, 1.f };
	constexpr float4 kCameraGizmoSecondary{ 0.35f, 0.65f, 1.f, 0.30f };
	constexpr float kCameraGizmoAxesLength = 0.25f;
	// Reverse infinite projections are clamped to a finite visualization length
	constexpr float kCameraGizmoMaxFar = 50.f;
	// Aspect fallback for perspective cameras with automatic aspect ratio
	constexpr float kCameraGizmoFallbackAspect = 16.f / 9.f;

	// Accumulates world-space debug line vertices into the mapped batch buffer
	class GizmoLineBuilder
	{
	public:

		GizmoLineBuilder(interop::LineVertex* dst, size_t maxVertexCount) :
			m_Dst{ dst }, m_MaxVertexCount{ maxVertexCount } {}

		size_t VertexCount() const { return m_VertexCount; }

		void AddLine(const float3& a, const float3& b, const float4& color)
		{
			if (m_VertexCount + 2 > m_MaxVertexCount)
				return;
			m_Dst[m_VertexCount++] = { float3{ a }, 0u, color };
			m_Dst[m_VertexCount++] = { float3{ b }, 0u, color };
		}

		// Circle centered at 'center', on the plane defined by two orthogonal unit axes
		void AddCircle(const float3& center, const float3& axisA, const float3& axisB, float radius, const float4& color)
		{
			const float twoPi = glm::pi<float>() * 2.f;

			float3 prev = center + axisA * radius;
			for (int i = 1; i <= kGizmoCircleSegments; ++i)
			{
				const float t = twoPi * (float)i / (float)kGizmoCircleSegments;
				const float3 p = center + axisA * (radius * cosf(t)) + axisB * (radius * sinf(t));
				AddLine(prev, p, color);
				prev = p;
			}
		}

		// Wireframe sphere approximated by three orthogonal circles
		void AddSphere(const float3& center, float radius, const float4& color)
		{
			AddCircle(center, float3{ 1.f, 0.f, 0.f }, float3{ 0.f, 1.f, 0.f }, radius, color);
			AddCircle(center, float3{ 1.f, 0.f, 0.f }, float3{ 0.f, 0.f, 1.f }, radius, color);
			AddCircle(center, float3{ 0.f, 1.f, 0.f }, float3{ 0.f, 0.f, 1.f }, radius, color);
		}

		// Rectangle centered at 'center', on the plane defined by two orthogonal unit axes
		void AddRect(const float3& center, const float3& axisA, const float3& axisB, float halfA, float halfB, const float4& color)
		{
			const float3 c0 = center - axisA * halfA - axisB * halfB;
			const float3 c1 = center + axisA * halfA - axisB * halfB;
			const float3 c2 = center + axisA * halfA + axisB * halfB;
			const float3 c3 = center - axisA * halfA + axisB * halfB;

			AddLine(c0, c1, color);
			AddLine(c1, c2, color);
			AddLine(c2, c3, color);
			AddLine(c3, c0, color);
		}

		// Frustum wireframe from the origin along unit 'dir': near/far rectangles and
		// the four connecting edges
		void AddFrustumBox(const float3& origin, const float3& dir, const float3& right, const float3& up,
			float nearDist, float nearHalfW, float nearHalfH, float farDist, float farHalfW, float farHalfH, const float4& color)
		{
			const auto corner = [origin, dir, right, up](float dist, float halfW, float halfH, int sx, int sy)
			{
				return origin + dir * dist + right * (halfW * (float)sx) + up * (halfH * (float)sy);
			};

			const float3 n0 = corner(nearDist, nearHalfW, nearHalfH, -1, -1);
			const float3 n1 = corner(nearDist, nearHalfW, nearHalfH, 1, -1);
			const float3 n2 = corner(nearDist, nearHalfW, nearHalfH, 1, 1);
			const float3 n3 = corner(nearDist, nearHalfW, nearHalfH, -1, 1);
			const float3 f0 = corner(farDist, farHalfW, farHalfH, -1, -1);
			const float3 f1 = corner(farDist, farHalfW, farHalfH, 1, -1);
			const float3 f2 = corner(farDist, farHalfW, farHalfH, 1, 1);
			const float3 f3 = corner(farDist, farHalfW, farHalfH, -1, 1);

			AddLine(n0, n1, color); AddLine(n1, n2, color); AddLine(n2, n3, color); AddLine(n3, n0, color);
			AddLine(f0, f1, color); AddLine(f1, f2, color); AddLine(f2, f3, color); AddLine(f3, f0, color);
			AddLine(n0, f0, color); AddLine(n1, f1, color); AddLine(n2, f2, color); AddLine(n3, f3, color);
		}

		// Cone wireframe with the apex at 'apex', slant length 'range' and half-angle 'angle'
		// along the unit vector 'dir'. Spokes connect the apex to evenly spaced base circle
		// vertices (set spokeCount to 0 to draw the base circle only).
		void AddCone(const float3& apex, const float3& dir, float range, float angle, const float4& circleColor, const float4& spokeColor, int spokeCount)
		{
			if (range <= 0.f || angle <= 0.f || angle >= glm::half_pi<float>())
				return;

			const float baseDist = range * cosf(angle);
			const float baseRadius = range * sinf(angle);
			const float3 baseCenter = apex + dir * baseDist;

			const float3 helper = (fabsf(dir.z) < 0.9f) ? float3{ 0.f, 0.f, 1.f } : float3{ 1.f, 0.f, 0.f };
			const float3 sideA = glm::normalize(glm::cross(dir, helper));
			const float3 sideB = glm::normalize(glm::cross(dir, sideA));

			const float twoPi = glm::pi<float>() * 2.f;
			float3 prev{};
			for (int i = 0; i <= kGizmoCircleSegments; ++i)
			{
				const float t = twoPi * (float)(i % kGizmoCircleSegments) / (float)kGizmoCircleSegments;
				const float3 p = baseCenter + sideA * (baseRadius * cosf(t)) + sideB * (baseRadius * sinf(t));

				if (i > 0)
					AddLine(prev, p, circleColor);

				if (spokeCount > 0 && i < kGizmoCircleSegments && (i % (kGizmoCircleSegments / spokeCount)) == 0)
					AddLine(apex, p, spokeColor);

				prev = p;
			}
		}

	private:

		interop::LineVertex* m_Dst;
		size_t m_MaxVertexCount;
		size_t m_VertexCount = 0;
	};

	// Point light: three world-axis-aligned rings at the light range, plus the
	// (smaller) source sphere when the light is not punctual
	void BuildPointLightGizmo(GizmoLineBuilder& builder, const alm::gfx::ScenePointLight* light)
	{
		const float3 center = light->GetNode()->GetWorldPosition();

		const float range = light->GetRange();
		if (range > 0.f)
			builder.AddSphere(center, range, kLightGizmoPrimary);

		const float sourceRadius = light->GetRadius();
		if (sourceRadius > 0.f && sourceRadius < range)
			builder.AddSphere(center, sourceRadius, kLightGizmoSecondary);
	}

	// Spot light: outer cone with spokes, inner cone (dimmed), axis line and the
	// (smaller) source sphere when the light is not punctual. The cone opens along
	// the node's local -Z axis.
	void BuildSpotLightGizmo(GizmoLineBuilder& builder, const alm::gfx::SceneSpotLight* light)
	{
		const auto node = light->GetNode();
		const float3 apex = node->GetWorldPosition();

		constexpr float4 localForward{ 0.f, 0.f, -1.f, 0.f };
		const float3 dir = glm::normalize(float3{ node->GetWorldTransform() * localForward });

		const float range = light->GetRange();
		const float outerAngle = light->GetOuterConeAngleRad();
		const float innerAngle = glm::min(light->GetInnerConeAngleRad(), outerAngle);

		builder.AddCone(apex, dir, range, outerAngle, kLightGizmoPrimary, kLightGizmoSecondary, 8);
		builder.AddCone(apex, dir, range, innerAngle, kLightGizmoSecondary, kLightGizmoSecondary, 0);

		if (range > 0.f)
			builder.AddLine(apex, apex + dir * range, kLightGizmoPrimary);

		const float sourceRadius = light->GetRadius();
		if (sourceRadius > 0.f)
			builder.AddSphere(apex, sourceRadius, kLightGizmoSecondary);
	}

	// Directional light: fixed-length arrow along the node's local -Z axis with a
	// 3D arrowhead (four chevrons so it reads from any angle)
	void BuildDirectionalLightGizmo(GizmoLineBuilder& builder, const alm::gfx::SceneDirectionalLight* light)
	{
		const auto node = light->GetNode();
		const float3 origin = node->GetWorldPosition();

		constexpr float4 localForward{ 0.f, 0.f, -1.f, 0.f };
		const float3 dir = glm::normalize(float3{ node->GetWorldTransform() * localForward });

		const float3 helper = (fabsf(dir.z) < 0.9f) ? float3{ 0.f, 0.f, 1.f } : float3{ 1.f, 0.f, 0.f };
		const float3 sideA = glm::normalize(glm::cross(dir, helper));
		const float3 sideB = glm::normalize(glm::cross(dir, sideA));

		const float3 tip = origin + dir * kDirectionalGizmoLength;
		const float3 headBase = tip - dir * (kDirectionalGizmoHeadSize * 0.7f);

		builder.AddLine(origin, tip, kLightGizmoPrimary);

		builder.AddLine(tip, headBase + sideA * kDirectionalGizmoHeadSize, kLightGizmoPrimary);
		builder.AddLine(tip, headBase - sideA * kDirectionalGizmoHeadSize, kLightGizmoPrimary);
		builder.AddLine(tip, headBase + sideB * kDirectionalGizmoHeadSize, kLightGizmoPrimary);
		builder.AddLine(tip, headBase - sideB * kDirectionalGizmoHeadSize, kLightGizmoPrimary);
	}

	// Camera: orientation cross at the origin and the projection volume wireframe
	// (frustum pyramid for perspective, box for orthographic), in blue
	void BuildCameraGizmo(GizmoLineBuilder& builder, const alm::gfx::SceneCamera* camera)
	{
		const float3 origin = camera->GetPosition();
		const float3 fwd = camera->GetForward();
		const float3 up = camera->GetUp();
		const float3 right = glm::normalize(glm::cross(fwd, up));

		builder.AddLine(origin, origin + right * kCameraGizmoAxesLength, kCameraGizmoSecondary);
		builder.AddLine(origin, origin + up * kCameraGizmoAxesLength, kCameraGizmoSecondary);
		builder.AddLine(origin, origin + fwd * kCameraGizmoAxesLength, kCameraGizmoSecondary);

		if (const auto* perspective = dynamic_cast<const alm::gfx::PerspectiveCamera*>(camera))
		{
			const float aspect = perspective->HasAspect() ? perspective->GetAspect() : kCameraGizmoFallbackAspect;
			const float halfFovTan = tanf(perspective->GetVerticalFOVRad() * 0.5f);

			const float nearDist = perspective->GetNear();
			const float farDist = glm::min(perspective->GetFar(), kCameraGizmoMaxFar);

			const float nearHalfH = halfFovTan * nearDist;
			const float nearHalfW = nearHalfH * aspect;
			const float farHalfH = halfFovTan * farDist;
			const float farHalfW = farHalfH * aspect;

			builder.AddFrustumBox(origin, fwd, right, up, nearDist, nearHalfW, nearHalfH, farDist, farHalfW, farHalfH, kCameraGizmoPrimary);
		}
		else if (const auto* orthographic = dynamic_cast<const alm::gfx::OrthographicCamera*>(camera))
		{
			const float halfW = orthographic->GetXMag();
			const float halfH = orthographic->GetYMag();

			builder.AddFrustumBox(origin, fwd, right, up,
				orthographic->GetNear(), halfW, halfH,
				orthographic->GetFar(), halfW, halfH, kCameraGizmoPrimary);
		}
	}
}

void alm::gfx::DebugRenderStage::ShowRenderBBoxes(SceneContentType boundsType, bool b)
{ 
	assert(HasBoundsCategory(boundsType));
	m_RenderBBoxes[(int)boundsType] = b; 
}

void alm::gfx::DebugRenderStage::Setup(RenderGraphBuilder& builder)
{
	m_TonemappedTexture = builder.GetTextureHandle("ToneMapped");
	m_SceneDepthTexture = builder.GetTextureHandle("SceneDepth");
	m_GBuffer2Texture = builder.GetTextureHandle("GBuffer2");

	m_FB = builder.RequestFramebuffer({ m_TonemappedTexture }, m_SceneDepthTexture, "DebufRSFB");

	builder.AddTextureDependency(m_TonemappedTexture, RenderGraph::AccessMode::Write,
		rhi::ResourceState::RENDERTARGET, rhi::ResourceState::RENDERTARGET);
	builder.AddTextureDependency(m_SceneDepthTexture, RenderGraph::AccessMode::Read,
		rhi::ResourceState::DEPTHSTENCIL, rhi::ResourceState::DEPTHSTENCIL);
	builder.AddTextureDependency(m_GBuffer2Texture, RenderGraph::AccessMode::Read,
		rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
}

void alm::gfx::DebugRenderStage::Render(alm::rhi::CommandListHandle commandList)
{
	RenderBBoxes(commandList);
	//RenderS2H(commandList);
	RenderHeightmapDebug(commandList);
	RenderSelectionLines(commandList);
};

void alm::gfx::DebugRenderStage::OnAttached()
{
	CreateBBoxPSO();
	CreateS2HPSO();
	CreatemHeightmapResources();
	CreateLinePSO();
}

void alm::gfx::DebugRenderStage::OnDetached()
{
	m_BBoxRenderResources = {};
	m_S2HRenderResources = {};
	m_HeightmapResources = {};
	m_LineRenderResources = {};
	m_FrameLineVertexBuffers.clear();
	m_LineBufferSizeBytes = 0;
	m_SelectedNode.reset();
}

void alm::gfx::DebugRenderStage::OnBackbufferResize()
{
	CreateBBoxPSO();
	CreateLinePSO();
}

std::pair<alm::rhi::BufferReadOnlyView, size_t> alm::gfx::DebugRenderStage::GetAABBOXBuffer(const Scene* scene, SceneContentType boundsType)
{
	// Check the number of aabox we need
	if (!scene)
		return { rhi::BufferReadOnlyView{ rhi::c_InvalidDescriptorIndex }, 0 };
	 
	// Collect all bboxes
	std::vector<alm::aabox3f> aabboxes;
	alm::gfx::SceneGraph::Walker walker{ *scene->GetSceneGraph() };
	while (walker)
	{
		const auto* node = *walker;
		if (has_any_flag(node->GetContentFlags(), ToFlag(boundsType)))
		{
			aabboxes.push_back(node->GetWorldBounds(boundsType));
			walker.Next();
		}
		else
		{
			walker.NextSibling();
		}
	}

	return FillBuffer(aabboxes);
}

std::pair<alm::rhi::BufferReadOnlyView, size_t> alm::gfx::DebugRenderStage::FillBuffer(const std::vector<alm::aabox3f>& aabboxes)
{
	rhi::Device* device = GetDeviceManager()->GetDevice();

	if (aabboxes.empty())
		return { rhi::BufferReadOnlyView{ rhi::c_InvalidDescriptorIndex }, 0 };

	auto buffer = device->CreateBuffer(
		rhi::BufferDesc{
			.memoryAccess = rhi::MemoryAccess::Upload,
			.shaderUsage = rhi::BufferShaderUsage::ReadOnly,
			.sizeBytes = aabboxes.size() * sizeof(interop::AABB),
			.stride = sizeof(interop::AABB) },
			rhi::ResourceState::SHADER_RESOURCE,
			"AABBOX buffer");

	auto* ptr = (interop::AABB*)buffer->Map();
	for (const auto& bbox : aabboxes)
	{
		ptr->min = bbox.min;
		ptr->max = bbox.max;
		++ptr;
	}
	buffer->Unmap();

	return { buffer->GetReadOnlyView(), aabboxes.size() };
}

void alm::gfx::DebugRenderStage::CreateBBoxPSO()
{
	// Load shaders
	{
		if (!m_BBoxRenderResources.VS)
		{
			m_BBoxRenderResources.VS = GetDeviceManager()->GetShaderFactory()->LoadShader(
				"AABOX_vs", rhi::ShaderType::Vertex);
		}
		if (!m_BBoxRenderResources.PS)
		{
			m_BBoxRenderResources.PS = GetDeviceManager()->GetShaderFactory()->LoadShader(
				"AABOX_ps", rhi::ShaderType::Pixel);
		}
	}

	// Create PSO
	{
		rhi::GraphicsPipelineStateDesc desc{
			.VS = m_BBoxRenderResources.VS.get_weak(),
			.PS = m_BBoxRenderResources.PS.get_weak(),
			.blendState {},
			.depthStencilState = {
				.depthTestEnable = true,
				.depthWriteEnable = false,
				.depthFunc = rhi::ComparisonFunc::Greater },
			.rasterState = {},
			.primTopo = rhi::PrimitiveTopology::LineList
		};

		m_BBoxRenderResources.PSO = GetDeviceManager()->GetDevice()->CreateGraphicsPipelineState(
			desc, m_RenderGraph->GetFrameBuffer(m_FB)->GetFramebufferInfo(), "DebugRenderStage");
	}
}

void alm::gfx::DebugRenderStage::CreateS2HPSO()
{
	if (!m_S2HRenderResources.CS)
	{
		m_S2HRenderResources.CS = GetDeviceManager()->GetShaderFactory()->LoadShader(
			"Debug_cs", rhi::ShaderType::Compute);
	}

	// Create PSO
	{
		rhi::ComputePipelineStateDesc desc{
			.CS = m_S2HRenderResources.CS.get_weak()
		};

		m_S2HRenderResources.PSO = GetDeviceManager()->GetDevice()->CreateComputePipelineState(
			desc, "DebugRenderStage_S2HPSO");
	}
}

void alm::gfx::DebugRenderStage::CreatemHeightmapResources()
{
	if (!m_HeightmapResources.CS)
	{
		m_HeightmapResources.CS = GetDeviceManager()->GetShaderFactory()->LoadShader(
			"HeightmapDebug_cs", rhi::ShaderType::Compute);
	}

	// Create PSO
	{
		rhi::ComputePipelineStateDesc desc{
			.CS = m_HeightmapResources.CS.get_weak()
		};

		m_HeightmapResources.PSO = GetDeviceManager()->GetDevice()->CreateComputePipelineState(
			desc, "HeightmapDebugPSO");
	}
}

void alm::gfx::DebugRenderStage::CreateLinePSO()
{
	if (!m_LineRenderResources.VS)
	{
		m_LineRenderResources.VS = GetDeviceManager()->GetShaderFactory()->LoadShader(
			"Line_vs", rhi::ShaderType::Vertex);
	}
	if (!m_LineRenderResources.PS)
	{
		m_LineRenderResources.PS = GetDeviceManager()->GetShaderFactory()->LoadShader(
			"Line_ps", rhi::ShaderType::Pixel);
	}

	rhi::BlendState blendState;
	blendState.renderTarget[0].blendEnable = true;

	rhi::GraphicsPipelineStateDesc desc{
		.VS = m_LineRenderResources.VS.get_weak(),
		.PS = m_LineRenderResources.PS.get_weak(),
		.blendState = blendState,
		.depthStencilState = {
			.depthTestEnable = true,
			.depthWriteEnable = false,
			.depthFunc = rhi::ComparisonFunc::Greater },
		.rasterState = {},
		.primTopo = rhi::PrimitiveTopology::LineList };

	m_LineRenderResources.PSO = GetDeviceManager()->GetDevice()->CreateGraphicsPipelineState(
		desc, m_RenderGraph->GetFrameBuffer(m_FB)->GetFramebufferInfo(), "DebugRenderStage_SelectionLines");
}

void alm::gfx::DebugRenderStage::EnsureLineBuffers()
{
	if (m_LineBufferSizeBytes != 0 && !m_FrameLineVertexBuffers.empty())
		return;

	auto* deviceManager = m_RenderGraph->GetDeviceManager();
	auto* device = deviceManager->GetDevice();

	const size_t requiredSize = kSelectionLineVertexCapacity * sizeof(interop::LineVertex);

	m_FrameLineVertexBuffers.clear();
	m_FrameLineVertexBuffers.resize(deviceManager->GetFramesInFlightCount());
	for (auto& buffer : m_FrameLineVertexBuffers)
	{
		buffer = device->CreateBuffer(
			rhi::BufferDesc{
				.memoryAccess = rhi::MemoryAccess::Upload,
				.shaderUsage = rhi::BufferShaderUsage::ReadOnly,
				.sizeBytes = requiredSize,
				.stride = sizeof(interop::LineVertex) },
				rhi::ResourceState::SHADER_RESOURCE,
				"Debug selection lines buffer");
	}

	m_LineBufferSizeBytes = requiredSize;
}

size_t alm::gfx::DebugRenderStage::BuildSelectionLines(alm::gfx::SceneGraphNode* node, interop::LineVertex* dst, size_t maxVertexCount)
{
	const auto* leaf = node->GetLeaf() ? node->GetLeaf().get() : nullptr;
	if (!leaf)
		return 0;

	GizmoLineBuilder builder{ dst, maxVertexCount };

	switch (leaf->GetType())
	{
	case alm::gfx::SceneGraphLeaf::Type::PointLight:
		BuildPointLightGizmo(builder, alm::checked_cast<const alm::gfx::ScenePointLight*>(leaf));
		break;

	case alm::gfx::SceneGraphLeaf::Type::SpotLight:
		BuildSpotLightGizmo(builder, alm::checked_cast<const alm::gfx::SceneSpotLight*>(leaf));
		break;

	case alm::gfx::SceneGraphLeaf::Type::DirectionalLight:
		BuildDirectionalLightGizmo(builder, alm::checked_cast<const alm::gfx::SceneDirectionalLight*>(leaf));
		break;

	case alm::gfx::SceneGraphLeaf::Type::Camera:
		BuildCameraGizmo(builder, alm::checked_cast<const alm::gfx::SceneCamera*>(leaf));
		break;

	default:
		return 0;
	}

	return builder.VertexCount();
}

void alm::gfx::DebugRenderStage::RenderSelectionLines(alm::rhi::CommandListHandle commandList)
{
	if (!m_LineRenderResources.PSO)
		return;

	alm::gfx::SceneGraphNode* selectedNode = m_SelectedNode.is_valid() ? m_SelectedNode.get() : nullptr;
	if (!selectedNode)
		return;

	EnsureLineBuffers();

	rhi::BufferOwner& vertexBuffer = m_FrameLineVertexBuffers[GetDeviceManager()->GetFrameModuleIndex()];
	if (!vertexBuffer)
		return;

	const size_t maxVertexCount = m_LineBufferSizeBytes / sizeof(interop::LineVertex);
	const size_t vertexCount = BuildSelectionLines(selectedNode, (interop::LineVertex*)vertexBuffer->Map(), maxVertexCount);
	vertexBuffer->Unmap();
	if (vertexCount == 0)
		return;

	interop::LineStageConstants shaderConstants;
	shaderConstants.sceneDI = GetRenderView()->GetSceneBufferUniformView();
	shaderConstants.lineVerticesDI = vertexBuffer->GetReadOnlyView();
	shaderConstants.cutDistance = -1.f;

	commandList->BeginRenderPass(
		m_RenderGraph->GetFrameBuffer(m_FB).get(),
		{ rhi::RenderPassOp{rhi::RenderPassOp::LoadOp::Load, rhi::RenderPassOp::StoreOp::Store} },
		rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Load, rhi::RenderPassOp::StoreOp::Store },
		{},
		rhi::RenderPassFlags::None);

	commandList->SetPipelineState(m_LineRenderResources.PSO.get());
	commandList->PushGraphicsConstants(0, shaderConstants);
	commandList->Draw((uint32_t)vertexCount);

	commandList->EndRenderPass();
}

void alm::gfx::DebugRenderStage::RenderBBoxes(alm::rhi::CommandListHandle commandList)
{
	const auto* scene = GetScene();
	if (!scene)
		return;

	const auto& sceneHeightmaps = scene->GetSceneGraph()->GetSceneHeightmaps();
	bool renderHeightmapsBBoxes = m_RenderHeightmapBBoxes && !sceneHeightmaps.empty();

	if (!any(m_RenderBBoxes) && !renderHeightmapsBBoxes)
		return;

	commandList->BeginRenderPass(
		m_RenderGraph->GetFrameBuffer(m_FB).get(),
		{ rhi::RenderPassOp{rhi::RenderPassOp::LoadOp::Load, rhi::RenderPassOp::StoreOp::Store} },
		rhi::RenderPassOp{ rhi::RenderPassOp::LoadOp::Load, rhi::RenderPassOp::StoreOp::Store },
		{},
		rhi::RenderPassFlags::None);

	commandList->SetPipelineState(m_BBoxRenderResources.PSO.get());

	for (int i = 0; i < (int)SceneContentType::_Size; ++i)
	{
		if (m_RenderBBoxes[i])
		{
			auto [bboxBufferDI, bboxCount] = GetAABBOXBuffer(scene, (SceneContentType)i);
			if (bboxCount == 0)
				continue;

			interop::DebugStageBBoxes shaderConstants;
			shaderConstants.sceneDI = GetRenderView()->GetSceneBufferUniformView();
			shaderConstants.aaboxDI = bboxBufferDI;
			commandList->PushGraphicsConstants(0, shaderConstants);

			commandList->DrawInstanced(24, bboxCount, 0);
		}
	}

	if (renderHeightmapsBBoxes)
	{
		auto tex = m_RenderGraph->GetTexture(m_TonemappedTexture);

		commandList->PushBarrier(rhi::Barrier::Texture(tex.get(),
			rhi::ResourceState::RENDERTARGET, rhi::ResourceState::UNORDERED_ACCESS));

		for (const auto* sceneHeightmap : sceneHeightmaps)
		{
			alm::gfx::HeightmapInstance* heightmapInstance = GetRenderView()->GetHeightmapInstance(sceneHeightmap);
			const auto& leafs = heightmapInstance->GetLeafNodes();

			if (leafs.empty())
				continue;

			std::vector<alm::aabox3f> bboxes;
			bboxes.reserve(leafs.size());

			for (const auto& node : leafs)
			{
				bboxes.push_back(heightmapInstance->GetAABoxWorldSpace(node));
			}

			auto [bboxBufferDI, bboxCount] = FillBuffer(bboxes);
			if (bboxCount == 0)
				continue;

			interop::DebugStageBBoxes shaderConstants;
			shaderConstants.sceneDI = GetRenderView()->GetSceneBufferUniformView();
			shaderConstants.aaboxDI = bboxBufferDI;
			commandList->PushGraphicsConstants(0, shaderConstants);

			commandList->DrawInstanced(24, bboxCount, 0);
		}
	}

	commandList->EndRenderPass();
}

void alm::gfx::DebugRenderStage::RenderS2H(alm::rhi::CommandListHandle commandList)
{
	commandList->SetPipelineState(m_S2HRenderResources.PSO.get());

	auto tex = m_RenderGraph->GetTexture(m_TonemappedTexture);
	const auto& texDesc = tex->GetDesc();

	commandList->PushBarrier(rhi::Barrier::Texture(tex.get(),
		rhi::ResourceState::RENDERTARGET, rhi::ResourceState::UNORDERED_ACCESS));

	interop::DebugStageS2H shaderConstants;
	shaderConstants.sceneDI = GetRenderView()->GetSceneBufferUniformView();
	shaderConstants.inputTextureDI = tex->GetStorageView();
	shaderConstants.outputTextureDI = tex->GetStorageView();
	shaderConstants.GBuffer2DI = m_RenderGraph->GetTextureSampledView(m_GBuffer2Texture);

	commandList->PushComputeConstants(0, shaderConstants);

	commandList->Dispatch(DivRoundUp(texDesc.width, 8u), DivRoundUp(texDesc.height, 8u), 1);

	commandList->PushBarrier(rhi::Barrier::Texture(tex.get(),
		rhi::ResourceState::UNORDERED_ACCESS, rhi::ResourceState::RENDERTARGET));
}

void alm::gfx::DebugRenderStage::RenderHeightmapDebug(alm::rhi::CommandListHandle commandList)
{
	if (!m_HeightmapDebug)
		return;

	const auto* scene = GetScene();
	if (!scene)
		return;

	const auto& sceneHeightmaps = scene->GetSceneGraph()->GetSceneHeightmaps();
	if (sceneHeightmaps.empty())
		return;

	const auto* renderView = GetRenderView();
	const auto* camera = GetCamera();
	auto tex = m_RenderGraph->GetTexture(m_TonemappedTexture);
	const auto& texDesc = tex->GetDesc();

	commandList->PushBarrier(rhi::Barrier::Texture(tex.get(),
		rhi::ResourceState::RENDERTARGET, rhi::ResourceState::UNORDERED_ACCESS));

	commandList->SetPipelineState(m_HeightmapResources.PSO.get());

	for (const auto* sceneHeightmap : sceneHeightmaps)
	{
		const alm::gfx::HeightmapInstance* heightmapInstance = renderView->GetHeightmapInstance(sceneHeightmap);
		const alm::gfx::Heightmap* heightmap = sceneHeightmap->GetHeightmap().get();

		const auto& leafs = heightmapInstance->GetLeafNodes();
		for (const auto& node : leafs)
		{
			auto bbox = heightmapInstance->GetAABoxWorldSpace(node);
			float3 worldCenter = bbox.center();

			auto [visible, pixel] = camera->WorldToPixel(worldCenter, uint2{ texDesc.width, texDesc.height });
			if (!visible)
				continue;

			interop::HeightmapDebugConstants shaderConstants;
			shaderConstants.inputTextureDI = tex->GetStorageView();
			shaderConstants.outputTextureDI = tex->GetStorageView();
			shaderConstants.screenPos = float2{ pixel.x, pixel.y };
			shaderConstants.coords = uint2{ node.CellIndex.x, node.CellIndex.y };
			shaderConstants.level = node.Level;
			shaderConstants.errWorld = heightmap->GetPatchErrorValue(node.Level, node.CellIndex);

			commandList->PushComputeConstants(0, shaderConstants);

			commandList->Dispatch(DivRoundUp(texDesc.width, 8u), DivRoundUp(texDesc.height, 8u), 1);
		}
	}

	commandList->PushBarrier(rhi::Barrier::Texture(tex.get(),
		rhi::ResourceState::UNORDERED_ACCESS, rhi::ResourceState::RENDERTARGET));
}