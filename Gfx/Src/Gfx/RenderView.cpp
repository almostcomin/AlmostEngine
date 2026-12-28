#include "Gfx/GfxPCH.h"
#include "Gfx/RenderView.h"
#include "Gfx/RenderStage.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/Camera.h"
#include "RHI/Device.h"
#include "Core/Log.h"
#include "Interop/RenderResources.h"
#include "Gfx/SceneGraph.h"
#include "Gfx/SceneLights.h"
#include "Gfx/UploadBuffer.h"
#include "Gfx/Util.h"
#include "Gfx/Mesh.h"
#include "Gfx/Material.h"
#include "Gfx/RenderGraph.h"
#include "Gfx/Renderable.h"
#include "Gfx/VisibleSetContext.h"
#include "Gfx/GpuSceneBuffers.h"
#include "Gfx/HeightmapInstance.h"
#include "Gfx/AtmosphereConfig.h"
#include "Gfx/SceneIBL.h"

static std::optional<double2> RayShellOutsideEarth(
	const double3& rayOrigin, const double3& rayDir,
	const double3& earthCenter, double earthRadius,
	double innerRadius, double outerRadius)
{
	auto tOuter = alm::RaySphereIntersection(rayOrigin, rayDir, earthCenter, outerRadius);
	if (!tOuter || tOuter->y <= 0.0)
		return std::nullopt;

	auto tInner = alm::RaySphereIntersection(rayOrigin, rayDir, earthCenter, innerRadius);

	double tShellNear = std::max(tOuter->x, 0.0);
	// If the origin is inside the inner sphere, the entry is tInner->y
	if (tInner && tInner->x < 0.0 && tInner->y > 0.0)
		tShellNear = std::max(tShellNear, tInner->y);
	double tShellFar = tOuter->y;

	auto tEarth = alm::RaySphereIntersection(rayOrigin, rayDir, earthCenter, earthRadius);
	double tEarthStart = 0.0;
	double tEarthEnd = std::numeric_limits<double>::infinity();

	if (tEarth && tEarth->y > 0.0)
	{
		if (tEarth->x >= 0.0)
			tEarthEnd = tEarth->x; // ray collides with earth
		else
			tEarthStart = tEarth->y; // rayOrigin is inside earth
	}
	// If tEarth is nullopt or both points are neg, the rays does not collide with earth

	double tNear = std::max(tShellNear, tEarthStart);
	double tFar = std::min(tShellFar, tEarthEnd);

	if (tNear >= tFar)
		return std::nullopt;

	return double2{ tNear, tFar };
}

alm::gfx::RenderView::RenderView(DeviceManager* deviceManager, const char* debugName) :
	RenderView{ nullptr, deviceManager, debugName }
{}

alm::gfx::RenderView::RenderView(ViewportSwapChainId viewportId, DeviceManager* deviceManager, const char* debugName) :
	m_ShadowmapEnabled{ true },
	m_PrevViewProjectionMatrix{ glm::identity<float4x4>() },
	m_PrevCameraPosition{ 0.f, 0.f, 0.f },
	m_ResetPrevFrameCamera{ true },
	m_BackbufferViewportOrigin{ 0, 0 },
	m_BackbufferViewportSize{ 0, 0 },
	m_ViewportSwapChainId{ viewportId },
	m_ShadowmapValid{ false },
	m_CloudsShadowmapValid{ false },
	m_FreezeCulling{ false },
	m_TimeSec{ 0.0 },
	m_TimeDeltaSec{ 0.f },
	m_DebugName{ debugName },
	m_DeviceManager{ deviceManager }
{
	rhi::Device* device = m_DeviceManager->GetDevice();

	rhi::CommandListParams params{
		.queueType = rhi::QueueType::Graphics
	};
	for (int i = 0; i < m_DeviceManager->GetFramesInFlightCount(); ++i)
	{
		m_BeginCommandLists.push_back(device->CreateCommandList(
			params, std::format("{} - BeginCmdList[{}]", m_DebugName, i)));
		m_EndCommandLists.push_back(device->CreateCommandList(
			params, std::format("{} - EndCmdList[{}]", m_DebugName, i)));
	}

	m_SceneConstants.InitUniformBuffer(sizeof(interop::SceneConstants), m_DeviceManager, "SceneUniformBuffer");

	m_CameraVisibleBuffer.InitRaw(alm::rhi::BufferShaderUsage::ReadOnly, 0, rhi::ResourceState::SHADER_RESOURCE,
		m_DeviceManager, "CameraVisibleIndices");
	m_ShadowMapVisibleBuffer.InitRaw(alm::rhi::BufferShaderUsage::ReadOnly, 0, rhi::ResourceState::SHADER_RESOURCE,
		m_DeviceManager, "ShadowMapVisibleIndices");
	m_DirLightsVisibleBuffer.InitStructured(alm::rhi::BufferShaderUsage::ReadOnly, 0, sizeof(interop::DirLightData),
		rhi::ResourceState::SHADER_RESOURCE, m_DeviceManager, "DirLightsVisibleBuffer");
	m_PointLightsVisibleBuffer.InitStructured(alm::rhi::BufferShaderUsage::ReadOnly, 0, sizeof(interop::PointLightData),
		rhi::ResourceState::SHADER_RESOURCE, m_DeviceManager, "PointLightsVisibleBuffer");
	m_SpotLightsVisibleBuffer.InitStructured(alm::rhi::BufferShaderUsage::ReadOnly, 0, sizeof(interop::SpotLightData),
		rhi::ResourceState::SHADER_RESOURCE, m_DeviceManager, "SpotLightsVisibleBuffer");

	m_RenderGraph = alm::make_unique_with_weak<RenderGraph>(this, debugName);

	ResetBackbufferViewport();
}

alm::gfx::RenderView::~RenderView()
{
	if (m_Scene)
	{
		m_Scene->DetachRenderView(weak_from_this());
	}
	m_RenderGraph.reset();
}

void alm::gfx::RenderView::SetScene(alm::weak<Scene> scene)
{
	m_CameraVisibleBuffer.Reset();
	m_ShadowMapVisibleBuffer.Reset();
	m_DirLightsVisibleBuffer.Reset();
	m_PointLightsVisibleBuffer.Reset();
	m_SpotLightsVisibleBuffer.Reset();

	if (m_Scene)
	{
		m_Scene->DetachRenderView(weak_from_this());
	}
	m_Scene = scene;
	if (m_Scene)
	{
		m_Scene->AttachRenderView(weak_from_this());
	}

	m_RenderGraph->OnSceneChanged();
}

void alm::gfx::RenderView::SetCamera(std::shared_ptr<alm::gfx::Camera> camera)
{
	m_Camera = camera;
	if (m_Camera)
	{
		m_Camera->SetAspect((float)m_BackbufferViewportSize.x / m_BackbufferViewportSize.y);
	}
}

void alm::gfx::RenderView::SetOffscreenBackbuffer(alm::rhi::FramebufferHandle backbuffer)
{
	m_OffscreenBackbuffer = backbuffer;
	ResetBackbufferViewport();
}

void alm::gfx::RenderView::SetBackbufferViewport(const uint2& origin, const uint2& size, bool force)
{
	m_BackbufferViewportOrigin = origin;

	if (force || size != m_BackbufferViewportSize)
	{
		m_BackbufferViewportSize = size;

		m_RenderGraph->OnRenderTargetSizeChanged(GetBackbufferSize(), m_BackbufferViewportSize);
		if (m_Camera)
		{
			m_Camera->SetAspect((float)m_BackbufferViewportSize.x / m_BackbufferViewportSize.y);
		}
	}
}

void alm::gfx::RenderView::ResetBackbufferViewport()
{
	SetBackbufferViewport(uint2{ 0u }, GetBackbufferSize(), false);
}

uint2 alm::gfx::RenderView::GetBackbufferSize() const
{
	auto fb = GetBackbuffer();
	return uint2{ fb->GetFramebufferInfo().width, fb->GetFramebufferInfo().height };
}

void alm::gfx::RenderView::RegisterHeightmap(const SceneHeightmap* sceneHeightmap)
{
	assert(m_HeightmapInstances.find(sceneHeightmap) == m_HeightmapInstances.end() &&
		"Heightmap already registered");
	m_HeightmapInstances.emplace(sceneHeightmap, std::make_unique<HeightmapInstance>(sceneHeightmap));
}

void alm::gfx::RenderView::UnregisterHeightmap(const SceneHeightmap* sceneHeightmap)
{
	assert(m_HeightmapInstances.find(sceneHeightmap) != m_HeightmapInstances.end() &&
		"Heightmap not registered");
	m_HeightmapInstances.erase(sceneHeightmap);
}

alm::rhi::FramebufferHandle alm::gfx::RenderView::GetBackbuffer() const
{
	if (m_OffscreenBackbuffer)
	{
		return m_OffscreenBackbuffer;
	}
	if (m_ViewportSwapChainId != nullptr)
	{
		return m_DeviceManager->GetViewportCurrentFramebuffer(m_ViewportSwapChainId);
	}
	return m_DeviceManager->GetCurrentFramebuffer();
}

alm::rhi::TextureHandle alm::gfx::RenderView::GetBackBufferColorRT(int idx)
{
	return GetBackbuffer()->GetColorTexture(idx);
}

alm::rhi::BufferUniformView alm::gfx::RenderView::GetSceneBufferUniformView()
{
	return m_SceneConstants.GetUniformView();
}

alm::rhi::BufferReadOnlyView alm::gfx::RenderView::GetCameraVisiblityBufferROView()
{
	return m_CameraVisibleBuffer.GetReadOnlyView();
}

alm::rhi::BufferReadOnlyView alm::gfx::RenderView::GetShadowMapVisibilityBufferROView()
{
	return m_ShadowMapVisibleBuffer.GetReadOnlyView();
}

void alm::gfx::RenderView::OnBackbufferResize(const uint2& oldSize, const uint2& newSize)
{
	const int2 bbDelta = int2(newSize) - int2(oldSize);
	const uint2 size = uint2(glm::max(int2(m_BackbufferViewportSize) + bbDelta, int2(1, 1)));
	const uint2 origin = glm::min(m_BackbufferViewportOrigin,
		uint2(glm::max(int2(newSize) - int2(size), int2(0))));
	
	SetBackbufferViewport(origin, size);
}

void alm::gfx::RenderView::Render(double timeSec, float timeDeltaSec, const MouseState& mouseState)
{
	ZoneScoped

	alm::rhi::FramebufferHandle frameBuffer = GetBackbuffer();
	if (!frameBuffer)
	{
		LOG_ERROR("No frame buffer specified. Nothing to render");
		return;
	}
	alm::gfx::GpuSceneBuffers* gpuSceneBuffers = m_DeviceManager->GetGpuSceneBuffers();

	// Update frustum
	if (m_Camera && !m_FreezeCulling)
	{
		m_CameraFrustum = m_Camera->GetFrustum();
	}

	rhi::ICommandList* beginCommandList = m_BeginCommandLists[m_DeviceManager->GetFrameModuleIndex()].get();
	beginCommandList->Open();
	beginCommandList->BeginMarker(m_DebugName.c_str());
	beginCommandList->BeginMarker("Begin commands");

	// Update common data
	m_TimeSec = timeSec;
	m_TimeDeltaSec = timeDeltaSec;
	m_MouseState = mouseState;
	m_MouseState.pos -= float2{ GetBackbufferViewport().first };

	if (m_Camera && m_ResetPrevFrameCamera)
	{
		m_PrevViewProjectionMatrix = m_Camera->GetViewProjectionMatrix();
		m_PrevCameraPosition = m_Camera->GetPosition();
		m_ResetPrevFrameCamera = false;
	}

	// Transients
	if (m_Scene)
	{
		gpuSceneBuffers->ResetTransients(m_Scene->GetGpuSceneBuffersHandle());

		// Update heightmaps, the only transients for the moment
		{
			const auto& fbInfo = frameBuffer->GetFramebufferInfo();
			UpdateHeightmaps({ fbInfo.width, fbInfo.height }, beginCommandList);
		}
		
		gpuSceneBuffers->FlushTransients(m_Scene->GetGpuSceneBuffersHandle(), beginCommandList);
	}

	// Collects draw infos for camera view
	UpdateCameraVisibleSet(beginCommandList);
	// Collects draw infos for shadowmap
	m_ShadowmapValid = UpdateShadowmapData(beginCommandList);
	m_CloudsShadowmapValid = UpdateCloudsShadowmapData(beginCommandList);

	// Updates visible lights buffers
	UpdateDirLightsVisibleBuffer(beginCommandList);
	UpdatePointLightsVisibleBuffer(beginCommandList);
	UpdateSpotLightsVisibleBuffer(beginCommandList);

	// Update the Scene constant buffer
	UpdateSceneConstantBuffer();

	// Back buffer is in COMMON state and need to be transitioned to RT
	beginCommandList->PushBarrier(rhi::Barrier::Texture(
		frameBuffer->GetDesc().ColorAttachments[0].texture.get(), rhi::ResourceState::PRESENT, rhi::ResourceState::RENDERTARGET));

	// Give the oportunity to the rendergraph to do some initial setup using beginCommandList
	m_RenderGraph->BeginRender(beginCommandList);

	// Done with beginCommandList
	beginCommandList->EndMarker();
	beginCommandList->Close();
	m_DeviceManager->GetDevice()->ExecuteCommandList(beginCommandList, alm::rhi::QueueType::Graphics);

	// Render the stages
	m_RenderGraph->Render(GetBackbuffer());

	// Finish rendering
	rhi::ICommandList* endCommandList = m_EndCommandLists[m_DeviceManager->GetFrameModuleIndex()].get();
	endCommandList->Open();
	endCommandList->BeginMarker("End commands");

	// Give the oportunity to the rendergraph to do some final operations using endCommandList
	m_RenderGraph->EndRender(endCommandList);

	// Back buffer to common so it can be presented
	endCommandList->PushBarrier(rhi::Barrier().Texture(
		frameBuffer->GetDesc().ColorAttachments[0].texture.get(), rhi::ResourceState::RENDERTARGET, rhi::ResourceState::PRESENT));

	endCommandList->EndMarker();
	endCommandList->EndMarker();
	endCommandList->Close();

	// Done with endCommandList
	m_DeviceManager->GetDevice()->ExecuteCommandList(endCommandList, alm::rhi::QueueType::Graphics);

	if (m_Camera)
	{
		m_PrevViewProjectionMatrix = m_Camera->GetViewProjectionMatrix();
		m_PrevCameraPosition = m_Camera->GetPosition();
	}
}

alm::rhi::TextureSampledView alm::gfx::RenderView::GetPrevExposureSampledView() const
{
	return m_PrevExposure ? m_PrevExposure->GetSampledView() : alm::rhi::TextureSampledView{ INVALID_DESCRIPTOR_INDEX };
}

alm::gfx::HeightmapInstance* alm::gfx::RenderView::GetHeightmapInstance(const SceneHeightmap* sceneHeightmap) const
{
	auto it = m_HeightmapInstances.find(sceneHeightmap);
	if (it != m_HeightmapInstances.end())
		return it->second.get();
	return nullptr;
}

float alm::gfx::RenderView::GetGpuFrameTime() const
{
	return m_RenderGraph->GetAggregatedGPUTimeMs();
}

void alm::gfx::RenderView::UpdateSceneConstantBuffer()
{
	interop::SceneConstants* sceneShaderConstant = (interop::SceneConstants*)m_SceneConstants.Map();
	*sceneShaderConstant = {};

	const float2 screenResolution = float2{ GetBackbufferSize() };
	const float2 viewportResolution = float2{ GetBackbufferViewportSize() };

	sceneShaderConstant->ScreenResolution = screenResolution;
	sceneShaderConstant->InvScreenResolution = 1.f / screenResolution;	
	sceneShaderConstant->ViewportResolution = viewportResolution;
	sceneShaderConstant->InvViewportResolution = 1.f / viewportResolution;
	sceneShaderConstant->ScreenAspect = screenResolution.x / screenResolution.y;
	sceneShaderConstant->ViewportAspect = viewportResolution.x / viewportResolution.y;

	sceneShaderConstant->Time = m_TimeSec;
	sceneShaderConstant->DeltaTime = m_TimeDeltaSec;
	sceneShaderConstant->MouseState = float4{
		m_MouseState.pos.x, m_MouseState.pos.y,
		m_MouseState.leftButton ? 1.f : 0.f,
		m_MouseState.rightButton ? 1.f : 0.f
	};

	// Camera
	if (m_Camera)
	{
		sceneShaderConstant->CamViewProjMatrix = m_Camera->GetViewProjectionMatrix();
		sceneShaderConstant->CamViewMatrix = m_Camera->GetViewMatrix();
		sceneShaderConstant->CamProjMatrix = m_Camera->GetProjectionMatrix();
		sceneShaderConstant->CamWorldPos = m_Camera->GetPosition();
		sceneShaderConstant->CamWorldDir = m_Camera->GetForward();
		sceneShaderConstant->CamZNear = m_Camera->GetZNear();
		const math::frustum3f& frustumPlanes = m_CameraFrustum;
		for (int i = 0; i < 6; ++i)
		{
			sceneShaderConstant->FrustumPlanes[i] = float4{ frustumPlanes[i] };
		}
		for (int i = 0; i < 6; ++i)
		{
			sceneShaderConstant->ShadowCasterPlanes[i] = float4{ m_ShadowCullPlanes[i] };
		}
	}
	else
	{
		sceneShaderConstant->CamViewProjMatrix = float4x4{ 1.f };
		sceneShaderConstant->CamViewMatrix = float4x4{ 1.f };
		sceneShaderConstant->CamProjMatrix = float4x4{ 1.f };
		sceneShaderConstant->CamWorldPos = float3{ 0.f };
		sceneShaderConstant->CamZNear = 0.f;
		for (int i = 0; i < 6; ++i)
		{
			sceneShaderConstant->FrustumPlanes[i] = float4{ 0.f, 0.f, 0.f, 0.f };
		}
		for (int i = 0; i < 6; ++i)
		{
			sceneShaderConstant->ShadowCasterPlanes[i] = float4{ 0.f, 0.f, 0.f, 0.f };
		}
	}
	sceneShaderConstant->InvCamViewProjMatrix = glm::inverse(sceneShaderConstant->CamViewProjMatrix);
	sceneShaderConstant->InvCamViewMatrix = glm::inverse(sceneShaderConstant->CamViewMatrix);
	sceneShaderConstant->InvCamProjMatrix = glm::inverse(sceneShaderConstant->CamProjMatrix);

	// Scene data
	if (m_Scene)
	{
		const LightingMode lightingMode = m_Scene->GetLightingMode();
		const AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();
		// ShadowMap matrices
		{
			sceneShaderConstant->ShadowMapWorldToClipMatrix = m_ShadowMapWorldToClipMatrix;
			sceneShaderConstant->ShadowMapViewToClipMatrix = m_ViewToShadowMapClipMatrix;
		}

		// Clouds
		{
			sceneShaderConstant->CloudsShadowmapWorldToClipMatrix = m_CloudsShadowMapWorldToClipMatrix;
			sceneShaderConstant->CloudsShadowmapSunPosition = m_CloudsShadowmapSunPosition;
		}

		const bool sunEnabled = atmos->Sun.is_valid() && atmos->Sun->IsEnabled() && 
								(lightingMode == LightingMode::Atmosphere) && atmos->SunLightEnabled;

		// Ambient
		{
			const float sunIlluminance = sunEnabled ? atmos->Sun->GetIlluminance() : 0.f;
			sceneShaderConstant->AmbientTop =
				float4{ atmos->Ambient.SkyColor * atmos->Ambient.Intensity * sunIlluminance, 0.f };
			sceneShaderConstant->AmbientBottom =
				float4{ atmos->Ambient.GroundColor * atmos->Ambient.Intensity * sunIlluminance, 0.f };
		}

		// Lights
		{
			if (sunEnabled)
			{
				sceneShaderConstant->MainDirLightEnabled = true;
				sceneShaderConstant->MainDirLight.viewSpaceDirection =
					glm::normalize(m_Camera->GetViewMatrix() * float4{ atmos->Sun->GetDirection(), 0.f });
				sceneShaderConstant->MainDirLight.illuminance = atmos->Sun->GetIlluminance();
				sceneShaderConstant->MainDirLight.color = atmos->Sun->GetColor();
				sceneShaderConstant->MainDirLight.tanHalfAngularSize = glm::tan(glm::radians(atmos->Sun->GetAngularSizeDeg()) / 2.f);
			}
			else
			{
				sceneShaderConstant->MainDirLightEnabled = false;
				sceneShaderConstant->MainDirLight.viewSpaceDirection = float3{ 0.f };
				sceneShaderConstant->MainDirLight.illuminance = 0.f;
				sceneShaderConstant->MainDirLight.color = float3{ 0.f };
				sceneShaderConstant->MainDirLight.tanHalfAngularSize = 0.f;
			}

			sceneShaderConstant->DirLightCount = m_DirLightsVisibleCount;
			sceneShaderConstant->DirLightsDataDI = m_DirLightsVisibleBuffer.GetReadOnlyView();
			sceneShaderConstant->PointLightCount = m_PointLightsVisibleCount;
			sceneShaderConstant->PointLightsDataDI = m_PointLightsVisibleBuffer.GetReadOnlyView();
			sceneShaderConstant->SpotLightCount = m_SpotLightsVisibleCount;
			sceneShaderConstant->SpotLightsDataDI = m_SpotLightsVisibleBuffer.GetReadOnlyView();;
		}

		// IBL
		{
			const SceneIBL* sceneIBL = m_Scene->GetSceneIBL();
			sceneShaderConstant->IBLEnabled = (lightingMode == LightingMode::Environment) &&
				sceneIBL->IsValid() ? 1 : 0;
			sceneShaderConstant->IBLLambCubemapTextureDI = sceneIBL->GetLambertSampledView();
			sceneShaderConstant->IBLGGXCubemapTextureDI = sceneIBL->GetGGXSampledView();
			sceneShaderConstant->IBLGGXCubeMipCount = sceneIBL->GetGGXTextureMipCount();
			sceneShaderConstant->IBLIntensity = sceneIBL->GetIntensity();
		}

		// Data buffers
		const alm::gfx::GpuSceneBuffers* gpuSceneBuffers = m_DeviceManager->GetGpuSceneBuffers();

		sceneShaderConstant->InstanceBufferDI = gpuSceneBuffers->GetInstancesBufferView(m_Scene->GetGpuSceneBuffersHandle());
		sceneShaderConstant->MeshesBufferDI = gpuSceneBuffers->GetMeshesBufferView();
		sceneShaderConstant->MaterialsBufferDI = gpuSceneBuffers->GetMaterialsBufferView();
		sceneShaderConstant->PatchDataBufferDI = gpuSceneBuffers->GetHeightmapPatchDataBufferView(m_Scene->GetGpuSceneBuffersHandle());
		sceneShaderConstant->TerrainMaterialsBufferDI = gpuSceneBuffers->GetTerrainMaterialsBufferView();
	}
	sceneShaderConstant->ExposureFactorTextureDI = GetPrevExposureSampledView();

	m_SceneConstants.Unmap();
}

void alm::gfx::RenderView::UpdateCameraVisibleSet(rhi::ICommandList* commandList)
{
	ZoneScoped;

	m_CameraVisibleSet.clear();
	m_CameraVisibleBounds.reset();
	if (!m_Camera || !m_Scene || !m_Scene->GetSceneGraph())
	{
		return;
	}

	VisibleSetContext context{ 
		.HeightmapInstances = &m_HeightmapInstances,
		.View = this };

	GetVisibleSet(
		context,
		m_Camera->GetPosition(),
		m_CameraFrustum.get_planes(),
		SceneContentType::Meshes,
		m_DeviceManager->GPUDrivenEnabled() ? nullptr : &m_CameraVisibleSet,
		&m_CameraVisibleBounds);

	if (!m_DeviceManager->GPUDrivenEnabled())
	{
		UpdateVisibilityShaderBuffer(m_CameraVisibleSet, m_CameraVisibleBuffer, commandList, "Camera Visible Buffer");
	}
}

bool alm::gfx::RenderView::UpdateShadowmapData(rhi::ICommandList* commandList)
{
	ZoneScoped;

	m_ShadowMapVisibleSet.clear();
	m_ShadowMapWorldToClipMatrix = {};
	m_ViewToShadowMapClipMatrix = {};

	if (!m_ShadowmapEnabled)
		return false;
	if (!m_Scene)
		return false;
	if (!m_CameraVisibleBounds.valid())
		return false;

	const AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();
	if (!atmos->Sun.is_valid() || !atmos->Sun->IsEnabled() || !atmos->Sun->ShadowsEnabled())
		return false;
	const double3 sunDir = atmos->Sun->GetDirection();

	const alm::aabox3f& worldCasterBoundsF = m_Scene->GetWorldBounds(SceneContentType::ShadowCasters);
	if (!worldCasterBoundsF.valid())
		return false;  // no shadow casters in the scene

	// Promote bounds to double for the precision-critical calculations
	const aabox3d cameraVisibleBoundsD(m_CameraVisibleBounds);
	const aabox3d worldCasterBoundsD(worldCasterBoundsF);

	// --- Build search volume (camera + world casters, extended in sun direction)
	//     for GetVisibleSet. This is NOT extracted — it's specific to shadow casters culling.

	// --- 1. Sun view matrix (arbitrary sunPos, it will be recalculated later)

	double3 sunPos = m_CameraVisibleBounds.center();
	const double3 sunUp = fabs(glm::dot(sunDir, { 0, 1, 0 })) > 0.999f ? double3(0, 0, 1) : double3(0, 1, 0);
	double4x4 sunViewMatrixD = glm::lookAtRH(sunPos, sunPos + sunDir, sunUp);

	// --- 2. Construct shadow search volume in sun-space

	aabox3d cameraBoundsSun = m_CameraVisibleBounds.transform(sunViewMatrixD);
	const aabox3d worldCasterBoundsSun = worldCasterBoundsD.transform(sunViewMatrixD);

	// Extends Z towards the sun (max.z positive is behind the sun in sun-space) 
	// so we cover any caster that could be betwween sun and shadow receivers
	cameraBoundsSun.max.z = std::max(cameraBoundsSun.max.z, worldCasterBoundsSun.max.z);
	// So cameraBoundsSun is the volume that includes all visible receivers extended towards sun direction
	// to include world shadow casters.

	// --- 3. Culling shadow casters using search volume

	const aabox3d searchVolumeWorldD = cameraBoundsSun.transform(glm::inverse(sunViewMatrixD));
	const aabox3f searchVolumeWorld(searchVolumeWorldD);  // back to float for the cull
	const auto searchPlanes = searchVolumeWorld.getClipPlanes();
	m_ShadowCullPlanes = searchPlanes;

	VisibleSetContext context{
		.HeightmapInstances = &m_HeightmapInstances,
		.View = this };
	aabox3f casterBoundsForShadowMapF;

	GetVisibleSet(
		context,
		float3{}, // unused: no back-to-front sorting for shadows
		searchPlanes,
		SceneContentType::ShadowCasters,
		m_DeviceManager->GPUDrivenEnabled() ? nullptr : &m_ShadowMapVisibleSet,
		&casterBoundsForShadowMapF);

	if (!casterBoundsForShadowMapF.valid())
		return false;  // no casters cast shadow on visible receivers
	// So casterBoundsForShadowMapF is the bbox of all the casters that cast shadow to something visible

	// Promote back to double for the precision-critical Z calculations
	const aabox3d casterBoundsForShadowMapD(casterBoundsForShadowMapF);

	// --- 4. Build matrices

	BuildSunSpaceShadowMatrices(casterBoundsForShadowMapD, &m_ShadowMapWorldToClipMatrix, &m_ViewToShadowMapClipMatrix, nullptr,
		nullptr, nullptr);

	// --- 5. Update visible set for shadowmap

	if (!m_DeviceManager->GPUDrivenEnabled())
	{
		UpdateVisibilityShaderBuffer(m_ShadowMapVisibleSet, m_ShadowMapVisibleBuffer, commandList, "Shadowmap Visible Buffer");
	}

	return true;
}

bool alm::gfx::RenderView::UpdateCloudsShadowmapData(rhi::ICommandList* commandList)
{
	ZoneScoped;

	m_CloudsShadowMapWorldToClipMatrix = {};
	m_CloudsShadowMapClipToTranslatedWorldMatrix = {};
	m_CloudsShadowmapSunPosition = {};
	m_CloudsZNear = 0.f;

	if (!m_Scene)
		return false;
	if (m_Scene->GetLightingMode() == LightingMode::Environment)
		return false;

	const AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();
	if (!atmos->CloudsSubsystemInitialized())
		return false;

	const aabox3d shadowBBox = BuildCloudsShadowVolume();
	if (!shadowBBox.valid())
		return false;

	BuildSunSpaceShadowMatrices(shadowBBox,
		&m_CloudsShadowMapWorldToClipMatrix, nullptr, &m_CloudsShadowMapClipToTranslatedWorldMatrix, &m_CloudsShadowmapSunPosition, &m_CloudsZNear);

	return true;
}

void alm::gfx::RenderView::UpdateDirLightsVisibleBuffer(rhi::ICommandList* commandList)
{
	ZoneScoped;

	m_DirLightsVisibleCount = 0;

	if (!m_Scene || !m_Scene->GetSceneGraph())
		return;

	const AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();
	const SceneDirectionalLight* sunLight = atmos->Sun.is_valid() ? atmos->Sun.get() : nullptr;

	const auto& dirLights = m_Scene->GetSceneGraph()->GetSceneDirLights();
	if (dirLights.empty())
		return;

	uint32_t reqSize = dirLights.size() * sizeof(interop::DirLightData);
	m_DirLightsVisibleBuffer.Grow(reqSize);  // Exact size, since directional light do not cull

	commandList->BeginMarker("DirLights Visible Buffer");

	// Copy to upload data
	UploadBuffer* uploadBuffer = m_DeviceManager->GetUploadBuffer();
	auto [data, offset] = uploadBuffer->RequestSpaceForBufferDataUpload(reqSize);

	auto* ptr = (interop::DirLightData*)data;
	for (const auto* dirLight : dirLights)
	{
		if (dirLight != sunLight && dirLight->IsEnabled())
		{
			ptr->viewSpaceDirection = glm::normalize(m_Camera->GetViewMatrix() * float4 { dirLight->GetDirection(), 0.f });
			ptr->illuminance = dirLight->GetIlluminance();
			ptr->color = dirLight->GetColor();
			ptr->tanHalfAngularSize = glm::tan(glm::radians(dirLight->GetAngularSizeDeg()) / 2.f);
			ptr++;
			m_DirLightsVisibleCount++;
		}
	}

	// Copy to buffer
	if (m_DirLightsVisibleCount > 0)
	{
		rhi::BufferHandle buffer = m_DirLightsVisibleBuffer.GetCurrentBuffer();

		commandList->PushBarrier(
			rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));

		commandList->CopyBufferToBuffer(buffer.get(), 0, uploadBuffer->GetBuffer().get(),
			offset, m_DirLightsVisibleCount * sizeof(interop::DirLightData));

		commandList->PushBarrier(
			rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));
	}

	commandList->EndMarker();
}

void alm::gfx::RenderView::UpdatePointLightsVisibleBuffer(rhi::ICommandList* commandList)
{
	ZoneScoped;

	m_PointLightsVisibleCount = 0;

	if (!m_Scene || !m_Scene->GetSceneGraph())
		return;

	const auto& frustum = m_CameraFrustum;
	auto testFrustum = [&frustum](const float3 & pos, float radius) -> bool
	{
		for (const auto& plane : frustum.get_planes())
		{
			if (plane.distance(pos) < -radius)
				return false;
		}
		return true;
	};

	std::vector<const alm::gfx::ScenePointLight*> visiblePointLights;
	alm::gfx::SceneGraph::Walker walker{ *m_Scene->GetSceneGraph() };
	while (walker)
	{
		auto node = *walker;
		if (has_any_flag(node->GetContentFlags(), SceneContentFlags::PointLights) &&
			node->Test(SceneContentType::PointLights, frustum.get_planes()))
		{
			auto leaf = node->GetLeaf();
			if (leaf && leaf->GetType() == SceneGraphLeaf::Type::PointLight)
			{
				const auto* pointLight = alm::checked_cast<const alm::gfx::ScenePointLight*>(leaf.get());
				if (pointLight->IsEnabled() && testFrustum(node->GetWorldPosition(), pointLight->GetRange()))
				{
					visiblePointLights.push_back(pointLight);
				}
			}
			walker.Next();
		}
		else
		{
			walker.NextSibling();
		}
	}
	m_PointLightsVisibleCount = visiblePointLights.size();

	if (m_PointLightsVisibleCount == 0)
		return;

	uint32_t reqSize = m_PointLightsVisibleCount * sizeof(interop::PointLightData);
	m_PointLightsVisibleBuffer.Grow(reqSize * 2);

	commandList->BeginMarker("PointLights Visible Buffer");

	rhi::BufferHandle buffer = m_PointLightsVisibleBuffer.GetCurrentBuffer();
	commandList->PushBarrier(
		rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));

	// Copy to upload data
	UploadBuffer* uploadBuffer = m_DeviceManager->GetUploadBuffer();
	auto [data, offset] = uploadBuffer->RequestSpaceForBufferDataUpload(reqSize);

	auto* ptr = (interop::PointLightData*)data;
	for (const auto* pointLight : visiblePointLights)
	{
		ptr->viewSpacePosition = m_Camera->GetViewMatrix() * float4 { pointLight->GetNode()->GetWorldPosition(), 1.f };
		ptr->range = pointLight->GetRange();
		ptr->color = pointLight->GetColor();
		ptr->intensity = pointLight->GetIntensity();
		ptr->radius = pointLight->GetRadius();
		ptr++;
	}

	// Copy to buffer
	commandList->CopyBufferToBuffer(buffer.get(), 0, uploadBuffer->GetBuffer().get(), offset, reqSize);

	commandList->PushBarrier(
		rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));

	commandList->EndMarker();
}

void alm::gfx::RenderView::UpdateSpotLightsVisibleBuffer(rhi::ICommandList* commandList)
{
	ZoneScoped;

	m_SpotLightsVisibleCount = 0;

	if (!m_Scene || !m_Scene->GetSceneGraph())
		return;

	const auto& frustum = m_CameraFrustum;
	auto testFrustum = [&frustum](const float3& pos, float radius) -> bool
	{
		for (const auto& plane : frustum.get_planes())
		{
			if (plane.distance(pos) < -radius)
				return false;
		}
		return true;
	};

	std::vector<const alm::gfx::SceneSpotLight*> visibleSpotLights;
	alm::gfx::SceneGraph::Walker walker{ *m_Scene->GetSceneGraph() };
	while (walker)
	{
		auto node = *walker;
		if (has_any_flag(node->GetContentFlags(), SceneContentFlags::SpotLights) &&
			node->Test(SceneContentType::SpotLights, frustum.get_planes()))
		{
			auto leaf = node->GetLeaf();
			if (leaf && leaf->GetType() == SceneGraphLeaf::Type::SpotLight)
			{
				const auto* spotLight = alm::checked_cast<const alm::gfx::SceneSpotLight*>(leaf.get());
				if (spotLight->IsEnabled() && testFrustum(node->GetWorldPosition(), spotLight->GetRange()))
				{
					visibleSpotLights.push_back(spotLight);
				}
			}
			walker.Next();
		}
		else
		{
			walker.NextSibling();
		}
	}
	m_SpotLightsVisibleCount = visibleSpotLights.size();

	if (m_SpotLightsVisibleCount == 0)
		return;

	uint32_t reqSize = m_SpotLightsVisibleCount * sizeof(interop::SpotLightData);
	m_SpotLightsVisibleBuffer.Grow(reqSize * 2);

	commandList->BeginMarker("SpotLights Visible Buffer");

	rhi::BufferHandle buffer = m_SpotLightsVisibleBuffer.GetCurrentBuffer();
	commandList->PushBarrier(
		rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));

	// Copy to upload data
	UploadBuffer* uploadBuffer = m_DeviceManager->GetUploadBuffer();
	auto [data, offset] = uploadBuffer->RequestSpaceForBufferDataUpload(reqSize);

	auto* ptr = (interop::SpotLightData*)data;
	for (const auto* spotLight : visibleSpotLights)
	{
		ptr->viewSpacePosition = m_Camera->GetViewMatrix() * float4 { spotLight->GetNode()->GetWorldPosition(), 1.f };
		ptr->viewSpaceDirection = glm::normalize(m_Camera->GetViewMatrix() * float4 { spotLight->GetDirection(), 0.f });
		ptr->range = spotLight->GetRange();
		ptr->color = spotLight->GetColor();
		ptr->intensity = spotLight->GetIntensity();
		ptr->radius = spotLight->GetRadius();
		ptr->cosInnerAngle = glm::cos(spotLight->GetInnerConeAngleRad());
		ptr->cosOuterAngle = glm::cos(std::max(spotLight->GetOuterConeAngleRad(), spotLight->GetInnerConeAngleRad() + 1e-3f));
		ptr++;
	}

	// Copy to buffer
	commandList->CopyBufferToBuffer(buffer.get(), 0, uploadBuffer->GetBuffer().get(), offset, reqSize);

	commandList->PushBarrier(
		rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));

	commandList->EndMarker();
}

void alm::gfx::RenderView::UpdateHeightmaps(const uint2& backbufferSize, rhi::ICommandList* commandList)
{
	ZoneScoped;

	commandList->BeginMarker("Heightmaps");

	if (m_Camera)
	{
		for (auto& [_, instance] : m_HeightmapInstances)
		{
			instance->Update(m_Camera.get(), backbufferSize, m_DeviceManager->GetGpuSceneBuffers(), m_Scene->GetGpuSceneBuffersHandle(),
				m_FreezeCulling);
		}
	}

	commandList->EndMarker();
}

void alm::gfx::RenderView::GetVisibleSet(const VisibleSetContext& context, const float3& eyePos,
	const std::span<const plane3f>& planes, SceneContentType type, RenderSet* opt_outRenderSet, aabox3f* opt_outBounds) const
{
	ZoneScoped;

	assert(HasRenderableCategory(type));
	const auto* gpuSceneBuffers = m_DeviceManager->GetGpuSceneBuffers();

	if(opt_outRenderSet)
		opt_outRenderSet->clear();

	if (!m_Scene || !m_Scene->GetSceneGraph())
		return;
	
	if (opt_outBounds)
		opt_outBounds->reset();

	alm::gfx::SceneGraph::Walker walker{ *m_Scene->GetSceneGraph() };
	while (walker)
	{
		auto node = *walker;
		if (has_any_flag(node->GetContentFlags(), ToFlag(type)) && node->Test(type, planes))
		{
			alm::weak<SceneGraphLeaf> leaf = node->GetLeaf();
			if (leaf && has_any_flag(leaf->GetRenderFlags(), SceneRenderFlags::Visible))
			{
				if (has_any_flag(leaf->GetContentFlags(), ToFlag(type)))
				{
					const auto* renderable = leaf->AsRenderable();
					if(renderable)
					{
						if (opt_outRenderSet)
						{
							const float3 worldCenter = node->GetWorldBounds(type).center();
							const float viewDepth = glm::distance2(worldCenter, eyePos);

							size_t prevSize = opt_outRenderSet->size();
							renderable->CollectDrawInfos(context, gpuSceneBuffers, *opt_outRenderSet);
							for(size_t i = prevSize; i < opt_outRenderSet->size(); ++i)
							{
								(*opt_outRenderSet)[i].ViewDepth = viewDepth;
							}
						}

						if (opt_outBounds)
						{
							auto leafWorldBounds = leaf->GetBounds().transform(node->GetWorldTransform());
							opt_outBounds->merge(leafWorldBounds);
						}
					}
				}
			}
			walker.Next();
		}
		else
		{
			walker.NextSibling();
		}
	}

	// If no render set requested, we have finished
	if (!opt_outRenderSet)
		return;

	// Canonical sort
	std::ranges::stable_sort(*opt_outRenderSet, CompareRenderableDrawInfo_Canonical);
}

void alm::gfx::RenderView::UpdateVisibilityShaderBuffer(const RenderSet& renderSet, gfx::MultiBuffer& multiBuffer,
	rhi::ICommandList* commandList, const char* marker)
{
	UploadBuffer* uploadBuffer = m_DeviceManager->GetUploadBuffer();

	size_t reqSize = renderSet.size() * sizeof(uint32_t);
	if (reqSize == 0)
		return;

	multiBuffer.Grow(reqSize * 2);

	if(marker)
		commandList->BeginMarker(marker);

	rhi::BufferHandle buffer = multiBuffer.GetCurrentBuffer();
	commandList->PushBarrier(
		rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));

	// Copy to upload data in canonical order
	auto [data, offset] = uploadBuffer->RequestSpaceForBufferDataUpload(reqSize);

	uint32_t* ptr = (uint32_t*)data;
	for (const RenderableDrawInfo& drawInfo : renderSet)
	{
		*ptr++ = drawInfo.InstanceIdx;
	}

	// Copy to buffer
	commandList->CopyBufferToBuffer(buffer.get(), 0, uploadBuffer->GetBuffer().get(), offset, reqSize);

	commandList->PushBarrier(
		rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));

	if (marker)
		commandList->EndMarker();
}

alm::aabox3d alm::gfx::RenderView::BuildCloudsShadowVolume() const
{
	ZoneScoped;

	const AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();
	if (!atmos->Sun.is_valid() || !atmos->Sun->IsEnabled() || !atmos->Sun->ShadowsEnabled())
		return aabox3d::get_empty();
	if (!atmos->CloudsSubsystemInitialized())
		return aabox3d::get_empty();

	const double3 earthCenter = atmos->EarthCenter;
	const double earthRadius = atmos->EarthRadius;
	const double innerRadius = atmos->EarthRadius + atmos->CloudsShape.CloudsLayerMinH;
	const double outerRadius = atmos->EarthRadius + atmos->CloudsShape.CloudsLayerMaxH;
	const double3 sunDir = atmos->Sun->GetDirection();
	const double3 cameraPos = m_Camera->GetPosition();

	// Reach along the view direction: at least the cloud layer tangent over the
	// ground (beyond it no cloud can cast onto visible terrain), and never less
	// than the configured value

	// Pitagoras: Tangent to a sphere.
	// Leg: d2 = a^2 − b^2 = (a + b) * (a - b)
	const double tangentDist = glm::sqrt((outerRadius + earthRadius) * (outerRadius - earthRadius));
	const double viewDistCap = tangentDist * 1.05;

	// Camera ray directions out of the frustum corners. The far corners are used on
	// purpose: the near corners sit ~1cm from the camera, so subtracting the float
	// camera position would drown the direction in quantization noise.
	const std::array<float3, 8> frustumCorners = m_Camera->GetWorldFrustumCorners();
	std::array<double3, 4> cornerDirs{};
	for (int i = 0; i < 4; ++i)
		cornerDirs[i] = glm::normalize(double3{ frustumCorners[4 + i] } - cameraPos);

	// The frustum is sampled as a regular UV grid of camera rays.
	constexpr uint32_t kGridSize = 16;
	constexpr uint32_t kRaySampleCount = 12;

	std::vector<double3> pointsD;
	pointsD.reserve(kGridSize * kGridSize * (kRaySampleCount + 1) * 3);

	// Clip the ray against the Earth
	auto clipRay = [&](const double3& origin, const double3& dir, double maxT) -> double
	{
		double t = maxT;
		auto tEarth = alm::RaySphereIntersection(origin, dir, earthCenter, earthRadius);
		if (tEarth && tEarth->x > 0.0 && tEarth->x < t)
			t = tEarth->x;
		return t;
	};

	// Adds the sample itself (if within the layer's reach) plus its cloud envelope
	// towards the sun, so the volume's near plane ends up right above the cloud
	// layer instead of flying up with the sky-bound rays.
	auto pushSampleColumn = [&](const double3& p)
	{
		if (glm::length(p - earthCenter) <= outerRadius)
			pointsD.push_back(p);

		const double3 sunRayDir = -sunDir;
		if (auto hit = RayShellOutsideEarth(p, sunRayDir, earthCenter, earthRadius, innerRadius, outerRadius))
		{
			const double tNear = glm::max(hit->x, 0.0);
			const double tFar = glm::min(hit->y, viewDistCap);
			if (tNear < tFar)
			{
				pointsD.push_back(p + sunRayDir * tNear);
				pointsD.push_back(p + sunRayDir * tFar);
			}
		}
	};

	// Bilinear fan over the corner directions: corners come in order (-,-), (+,-), (-,+), (+,+) in clip space.
	for (uint32_t j = 0; j < kGridSize; ++j)
	{
		const double v = (double(j) + 0.5) / double(kGridSize);
		const double3 dirL = glm::normalize(glm::mix(cornerDirs[0], cornerDirs[2], v));
		const double3 dirR = glm::normalize(glm::mix(cornerDirs[1], cornerDirs[3], v));

		for (uint32_t i = 0; i < kGridSize; ++i)
		{
			const double u = (double(i) + 0.5) / double(kGridSize);
			const double3 dir = glm::normalize(glm::mix(dirL, dirR, u));

			// Depth samples along the ray up to its Earth hit (or the distance cap),
			// so the volume covers the receiver region this ray looks at.
			const double hitT = clipRay(cameraPos, dir, viewDistCap);
			for (uint32_t s = 0; s <= kRaySampleCount; ++s)
			{
				const double t = hitT * (double(s) / double(kRaySampleCount));
				pushSampleColumn(cameraPos + dir * t);
			}
		}
	}

	aabox3d result{ aabox3d::InitEmpty };
	for (const auto& p : pointsD)
		result.merge(p);

	return result;
}

void alm::gfx::RenderView::BuildSunSpaceShadowMatrices(const aabox3d& shadowVolumeWorld,
	float4x4* opt_out_worldToClip, float4x4* opt_out_viewToShadowClip, float4x4* opt_out_clipToTranslatedWorld,
	float3* opt_out_sunPos, float* opt_out_zNear) const
{
	const AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();
	assert(atmos->Sun.is_valid());
	const double3 sunDir = atmos->Sun->GetDirection();

	// Initial sun view matrix (sunPos will be slid later)
	double3 sunPos = shadowVolumeWorld.center();
	const double3 sunUp = fabs(glm::dot(sunDir, { 0, 1, 0 })) > 0.999f ?
		double3(0, 0, 1) : double3(0, 1, 0);
	double4x4 sunViewMatrixD = glm::lookAtRH(sunPos, sunPos + sunDir, sunUp);

	// Transform shadow volume to sun-space
	aabox3d sceneBoundsSun = shadowVolumeWorld.transform(sunViewMatrixD);

	// Slide sunPos so zNear >= 0 (reversed-Z: max.z in sun-space <= 0)
	sunPos -= sunDir * sceneBoundsSun.max.z;
	sunViewMatrixD = glm::lookAtRH(sunPos, sunPos + sunDir, sunUp);
	sceneBoundsSun = shadowVolumeWorld.transform(sunViewMatrixD);
	// Safety net for residual numerical errors
	sceneBoundsSun.max.z = std::min(sceneBoundsSun.max.z, 0.0);

	const double zNearD = -sceneBoundsSun.max.z;
	const double zFarD = -sceneBoundsSun.min.z;
	assert(zNearD >= 0.0);
	assert(zFarD >= zNearD);

	// Ortho projection (reversed-Z)
	const double4x4 sunProjMatrixD = BuildOrthoInvZ_d(
		sceneBoundsSun.min.x, sceneBoundsSun.max.x,
		sceneBoundsSun.min.y, sceneBoundsSun.max.y,
		zNearD, zFarD);

	// Combined matrices (double -> float)
	const double4x4 sunWorldToClipD = sunProjMatrixD * sunViewMatrixD;
	const double4x4 cameraViewMatrixD = m_Camera->GetViewMatrix();
	const double4x4 viewToShadowMapClipD = sunWorldToClipD * glm::inverse(cameraViewMatrixD);

	if (opt_out_worldToClip)
	{
		*opt_out_worldToClip = float4x4{ sunWorldToClipD };
	}

	if (opt_out_viewToShadowClip)
	{
		*opt_out_viewToShadowClip = float4x4{ viewToShadowMapClipD };
	}

	if (opt_out_clipToTranslatedWorld)
	{
		float4x4 invView = glm::inverse(sunViewMatrixD);
		invView[3] = float4(0.f, 0.f, 0.f, 1.f);   // zero translation
		float4x4 invProj = glm::inverse(sunProjMatrixD);
		*opt_out_clipToTranslatedWorld = invView * invProj;
	}

	if (opt_out_sunPos)
	{
		*opt_out_sunPos = sunPos;
	}

	if (opt_out_zNear)
	{
		*opt_out_zNear = zNearD;
	}
}
