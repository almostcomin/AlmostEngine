#include "Gfx/GfxPCH.h"
#include "Gfx/RenderStages/RTDeferredLightingRenderStage.h"
#include "Gfx/DeviceManager.h"
#include "RHI/Device.h"
#include "Gfx/ShaderFactory.h"
#include "Gfx/CommonResources.h"
#include "Interop/RenderResources.h"
#include "Gfx/MeshInstance.h"
#include "Gfx/Mesh.h"
#include "Gfx/RenderGraphBuilder.h"
#include "Gfx/RenderView.h"

alm::gfx::RTDeferredLightingRenderStage::RTDeferredLightingRenderStage() = default;

alm::gfx::RTDeferredLightingRenderStage::~RTDeferredLightingRenderStage() = default;

void alm::gfx::RTDeferredLightingRenderStage::Setup(RenderGraphBuilder& builder)
{
	m_SceneColorTexture = builder.CreateColorTarget("SceneColor", 1, RenderGraph::SizeSpace::SceneViewport, 1, rhi::Format::RGBA16_FLOAT, true);
	
	m_SceneDepthTexture = builder.GetTextureHandle("SceneDepth");
	m_ShadowmapTexture = builder.GetTextureHandle("Shadowmap");
	m_CloudsShadowmapTexture = builder.GetTextureHandle("CloudsShadowmap");
	m_GBuffer0Texture = builder.GetTextureHandle("GBuffer0");
	m_GBuffer1Texture = builder.GetTextureHandle("GBuffer1");
	m_GBuffer2Texture = builder.GetTextureHandle("GBuffer2");
	m_GBuffer3Texture = builder.GetTextureHandle("GBuffer3");
	m_AmbientOcclusionTexture = builder.GetTextureHandle("AmbientOcclusion");

	builder.AddTextureDependency(m_SceneColorTexture, RenderGraph::AccessMode::Write, rhi::ResourceState::UNORDERED_ACCESS, rhi::ResourceState::UNORDERED_ACCESS);

	builder.AddTextureDependency(m_SceneDepthTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_ShadowmapTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer0Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer1Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer2Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_GBuffer3Texture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	builder.AddTextureDependency(m_AmbientOcclusionTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);

	if (m_CloudsShadowmapTexture.IsValid())
	{
		builder.AddTextureDependency(m_CloudsShadowmapTexture, RenderGraph::AccessMode::Read, rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::SHADER_RESOURCE);
	}
}

void alm::gfx::RTDeferredLightingRenderStage::Render(alm::rhi::CommandListHandle commandList)
{
	if (!GetScene())
		return;

	GpuSceneBuffers* gpuSceneBuffers = GetDeviceManager()->GetGpuSceneBuffers();

	alm::rhi::TextureHandle shadowmapTex = GetRenderView()->IsShadowmapValid() ?
		m_RenderGraph->GetTexture(m_ShadowmapTexture) : rhi::TextureHandle{};
	float2 shadowMapResolution = { 0.f, 0.f };
	rhi::TextureSampledView shadowmapSampled = {};
	if (shadowmapTex)
	{
		shadowMapResolution = { (float)shadowmapTex->GetDesc().width, (float)shadowmapTex->GetDesc().height };
		shadowmapSampled = shadowmapTex->GetSampledView();
	}

	commandList->SetPipelineState(m_PSO.get());

	interop::RTDeferredLightingConstants shaderConstants;
	shaderConstants.sceneDI = GetRenderView()->GetSceneBufferUniformView();
	shaderConstants.sceneDepthDI = m_RenderGraph->GetTextureSampledView(m_SceneDepthTexture);
	shaderConstants.shadowMapDI = shadowmapSampled;
	shaderConstants.GBuffer0DI = m_RenderGraph->GetTextureSampledView(m_GBuffer0Texture);
	shaderConstants.GBuffer1DI = m_RenderGraph->GetTextureSampledView(m_GBuffer1Texture);
	shaderConstants.GBuffer2DI = m_RenderGraph->GetTextureSampledView(m_GBuffer2Texture);
	shaderConstants.GBuffer3DI = m_RenderGraph->GetTextureSampledView(m_GBuffer3Texture);
	shaderConstants.SSAO_DI = m_RenderGraph->GetTextureSampledView(m_AmbientOcclusionTexture);
	shaderConstants.CloudsShadowmapDI = m_CloudsShadowmapTexture.IsValid() ?
		m_RenderGraph->GetTextureSampledView(m_CloudsShadowmapTexture) : rhi::TextureSampledView{};
	shaderConstants.oneOverShadowmapResolution = 1.f / shadowMapResolution;
	shaderConstants.OutputTexDI = m_RenderGraph->GetTextureStorageView(m_SceneColorTexture);
	shaderConstants.TLAS_DI = gpuSceneBuffers->GetTLASBufferView(GetScene()->GetGpuSceneBuffersHandle());

	shaderConstants.MaterialChannel = (uint)m_MaterialChannel;
	shaderConstants.ShowSSAO = m_ShowSSAO;
	shaderConstants.ShowShadowmap = m_ShowShadowmap;

	commandList->PushComputeConstants(0, shaderConstants);

	alm::rhi::DispatchRaysDesc desc = {};
	desc.Width = GetRenderView()->GetBackbufferViewportSize().x;
	desc.Height = GetRenderView()->GetBackbufferViewportSize().y;
	desc.Depth = 1;
	desc.RaygenVA = m_SBT.RaygenVA;
	desc.RaygenSize = m_SBT.RaygenSize;
	desc.MissVA = m_SBT.MissVA;
	desc.MissStride = m_SBT.MissStride;
	desc.MissSize = m_SBT.MissSize;
	desc.HitGroupVA = m_SBT.HitGroupVA;
	desc.HitGroupStride = m_SBT.HitGroupStride;
	desc.HitGroupSize = m_SBT.HitGroupSize;
	// TODO: Callable

	commandList->DispatchRays(desc);
}

void alm::gfx::RTDeferredLightingRenderStage::OnAttached()
{
	alm::gfx::DeviceManager* deviceManager = GetDeviceManager();
	alm::gfx::ShaderFactory* shaderFactory = deviceManager->GetShaderFactory();
	rhi::Device* device = deviceManager->GetDevice();

	// Load shaders
	{
		m_RayGenShader = shaderFactory->LoadShader("RTDeferredLighting", rhi::ShaderType::RayGeneration);
		m_MissShader = shaderFactory->LoadShader("RTDeferredLighting", rhi::ShaderType::Miss);
		//m_HitShader = shaderFactory->LoadShader("RTDeferredLighting", rhi::ShaderType::ClosestHit);
	}
	constexpr const char* kHitGroupExport = "DefaultHit";

	// Create PSO
	{
		rhi::RaytracingPipelineStateDesc desc = {};
		desc.RayGenerationShader = m_RayGenShader.get_weak();
		desc.MissShaders.emplace_back(m_MissShader.get_weak());
		//desc.HitGroups.emplace_back(
		//	kHitGroupExport, m_HitShader.get_weak(), nullptr, nullptr);

		m_PSO = device->CreateRaytracingPipelineState(desc, "RTDeferredLightingRenderStage");
	}

	// Shader Binding Table
	{
		alm::rhi::RaytracingSBTDesc desc = {};
		desc.PSO = m_PSO.get_weak();
		desc.RaygenExport = rhi::GetRayTracingShaderFunctionName(rhi::ShaderType::RayGeneration);
		desc.MissExports = { rhi::GetRayTracingShaderFunctionName(rhi::ShaderType::Miss) };
		//desc.HitGroupExports = { kHitGroupExport };

		m_SBT = device->CreateShaderBindingTable(desc, "RTDeferredLightingRenderStage");
	}
}

void alm::gfx::RTDeferredLightingRenderStage::OnDetached()
{
	alm::rhi::Device* device = GetDeviceManager()->GetDevice();

	device->ReleaseQueued(std::move(m_SBT.Buffer));
	m_SBT = {};

	device->ReleaseQueued(std::move(m_PSO));
	device->ReleaseQueued(std::move(m_RayGenShader));
}

void alm::gfx::RTDeferredLightingRenderStage::OnBackbufferResize()
{
}