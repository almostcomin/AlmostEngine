#include "Framework/FrameworkPCH.h"
#include "Framework/FrameworkApp.h"
#include "Framework/UI/FrameworkUI.h"
#include "Framework/UI/ImPlot/implot.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/Scene.h"
#include "Gfx/Camera.h"
#include "Gfx/RenderView.h"
#include "Gfx/TextureCache.h"
#include "Gfx/RenderStages/GPUCullingRenderStage.h"
#include "Gfx/RenderStages/CompositeRenderStage.h"
#include "Gfx/RenderStages/DebugRenderStage.h"
#include "Gfx/RenderStages/DepthPrepassRenderStage.h"
#include "Gfx/RenderStages/GBuffersRenderStage.h"
#include "Gfx/RenderStages/DeferredLightingRenderStage.h"
#include "Gfx/RenderStages/RTDeferredLightingRenderStage.h"
#include "Gfx/RenderStages/MaterialChannelDebugRenderStage.h"
#include "Gfx/RenderStages/ShadowmapRenderStage.h"
#include "Gfx/RenderStages/ToneMappingRenderStage.h"
#include "Gfx/RenderStages/GridRenderStage.h"
#include "Gfx/RenderStages/LinearizeDepthRenderStage.h"
#include "Gfx/RenderStages/SSAORenderStage.h"
#include "Gfx/RenderStages/WireframeRenderStage.h"
#include "Gfx/RenderStages/WBOITAccumRenderStage.h"
#include "Gfx/RenderStages/WBOITResolveRenderStage.h"
#include "Gfx/RenderStages/TransmissiveRenderStage.h"
#include "Gfx/RenderStages/BloomRenderStage.h"
#include "Gfx/RenderStages/SimpleSkyRenderStage.h"
#include "Gfx/RenderStages/CubemapSkyRenderStage.h"
#include "Gfx/RenderStages/ImGuiRenderStage.h"
#include "Gfx/RenderStages/CloudsShadowMapRenderStage.h"
#include "Gfx/RenderStages/ObjectOutlineRenderStage.h"
#include "Gfx/RenderStages/ExposureRenderStage.h"
#include "Gfx/ImGUIViewportsRenderer.h"
#include "Gfx/SceneImport.h"
#include "Gfx/SceneGraph.h"
#include "Gfx/MeshInstance.h"
#include "Gfx/SceneLights.h"
#include "Gfx/Mesh.h"
#include "Gfx/Material.h"
#include "Gfx/AtmosphereConfig.h"
#include "Gfx/RaycastHit.h"
#include "Gfx/SceneIBL.h"
#include "RHI/Device.h"
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_init.h>
#include <imgui/imgui_impl_sdl3.h>

namespace
{

alm::fw::FrameworkApp::AppArgs ParseArgs(int argc, char* argv[])
{
	alm::fw::FrameworkApp::AppArgs args;
	for (int i = 1; i < argc - 1; i++)
	{
		if (argv[i][0] == '-')
		{
			args[argv[i] + 1] = argv[i + 1];
			i++;
		}
	}
	return args;
}

} // anonymous namespace

int SDL_main(int argc, char* argv[])
{
	auto app = CreateApp();
	auto args = ParseArgs(argc, argv);
	app->Run(args);

	return 0;
}

alm::fw::FrameworkApp::FrameworkApp(const std::string& name, RenderStageSetMode renderStageSetMode) :
	m_FrameworkUI{ nullptr },
	m_Window{ nullptr },
	m_Name{ name },
	m_RenderStageSetMode{ renderStageSetMode },
	m_ArrowMeshScale{ 1.f }
{}

alm::fw::FrameworkApp::~FrameworkApp()
{}

void alm::fw::FrameworkApp::Run(const AppArgs& args)
{
	m_StartupArgs = args;

	alm::log::SetOutputToConsole(GetStartupArgBool("console_log").value_or(false));

	LOG_INFO("Initializing FrameworkApp...");

	const std::string workingDir = alm::ToUtf8(std::filesystem::current_path());
	LOG_INFO("Working directory: '{}'", workingDir.c_str());

	if (!InitInternal())
		return;
	Initialize();
	RefreshUIData();

	// Set viewport before first frame
	if (m_FrameworkUI)
	{
		m_FrameworkUI->WarmUpFrame();
		auto vp = m_FrameworkUI->GetCentralViewport();
		if (vp)
			m_MainRenderView->SetBackbufferViewport(vp->first, vp->second);
		else
			m_MainRenderView->ResetBackbufferViewport();
	}

	// Set rendergraph ready
	m_MainRenderView->GetRenderGraph()->Compile();

	MainLoop();

	Shutdown();
	ShutdownInternal();
}

std::optional<bool> alm::fw::FrameworkApp::GetStartupArgBool(const std::string& key)
{
	auto it = m_StartupArgs.find(key);
	if (it == m_StartupArgs.end())
		return std::nullopt;

	return it->second == "0" ? false : true;
}

std::optional<std::string> alm::fw::FrameworkApp::GetStartupArgString(const std::string& key)
{
	auto it = m_StartupArgs.find(key);
	if (it == m_StartupArgs.end())
		return std::nullopt;

	return it->second;
}

std::optional<int> alm::fw::FrameworkApp::GetStartupArgInt(const std::string& key)
{
	auto it = m_StartupArgs.find(key);
	if (it == m_StartupArgs.end())
		return std::nullopt;

	int value;
	auto [_, ec] = std::from_chars(it->second.data(), it->second.data() + it->second.size(), value);
	if (ec == std::errc())
	{
		return value;
	}
	return std::nullopt;
}

void alm::fw::FrameworkApp::RefreshUIData()
{
	if (!m_FrameworkUI)
		return;

	alm::gfx::RenderGraph* renderGraph = m_MainRenderView->GetRenderGraph().get();
	alm::gfx::DisplaySettings* displaySettings = m_DeviceManager->GetDisplaySettings();

	auto shadowmapRS = renderGraph->GetRenderStage<alm::gfx::ShadowmapRenderStage>();
	auto simpleSkyRS = renderGraph->GetRenderStage<alm::gfx::SimpleSkyRenderStage>();
	auto atmosSkyRS = renderGraph->GetRenderStage<alm::gfx::AtmosSkyRenderStage>();
	auto cloudsRS = renderGraph->GetRenderStage<alm::gfx::CloudsRenderStage>();
	auto SSAORS = renderGraph->GetRenderStage<alm::gfx::SSAORenderStage>();
	auto exposureRS = renderGraph->GetRenderStage<alm::gfx::ExposureRenderStage>();
	auto tonemappingRS = renderGraph->GetRenderStage<alm::gfx::ToneMappingRenderStage>();
	auto& data = m_FrameworkUI->FrameworkData;

	if (shadowmapRS)
	{
		data.ShadowmapSize = shadowmapRS->GetSize();
	}

	const gfx::AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();

	data.SunLightEnabled = atmos->SunLightEnabled;
	if (atmos->Sun.is_valid())
	{
		auto [elevationRad, azimuthRad] = DirToElevationAzimuthRad(atmos->Sun->GetDirection());
		data.SunParams.ElevationDeg = glm::degrees(elevationRad);
		data.SunParams.AzimuthDeg = glm::degrees(azimuthRad);
		data.SunParams.Illuminance = atmos->Sun->GetIlluminance();
		data.SunParams.AngularSizeDeg = atmos->Sun->GetAngularSizeDeg();
		data.SunParams.Color = atmos->Sun->GetColor();
	}

	data.AmbientParams = atmos->Ambient;
	data.AtmosSkyParams = atmos->Sky;

	if (gfx::SceneIBL* sceneIBL = m_Scene->GetSceneIBL())
		data.IBLIntensity = sceneIBL->GetIntensity();

	if (simpleSkyRS)
		data.SimpleSkyParams = simpleSkyRS->GetSkyParams();

	if (atmosSkyRS)
		data.AtmosSkySimParams = atmosSkyRS->GetSimParams();

	if (cloudsRS)
	{
		data.CloudsSimParams = cloudsRS->GetCloudsSimParams();
		data.CloudsRTDenom = cloudsRS->GetRenderTargetDenominator();
	}

	if (SSAORS)
	{
		data.SSAO.Radius = SSAORS->GetRadius();
		data.SSAO.Power = SSAORS->GetPower();
		data.SSAO.Bias = SSAORS->GetBias();
	}

	if (exposureRS)
	{
		data.Exposure.ModeIdx = (int)exposureRS->GetMode();
		data.Exposure.EV100 = exposureRS->GetEV100();
		data.Exposure.MinLogLuminance = exposureRS->GetMinLogLuminance();
		data.Exposure.LogLuminanceRange = exposureRS->GetLogLuminanceRange();
		data.Exposure.AdaptationUpSpeed = exposureRS->GetAdaptationUpSpeed();
		data.Exposure.AdaptationDownSpeed = exposureRS->GetAdaptationDownSpeed();
		data.Exposure.MiddleGrayNits = exposureRS->GetMiddleGray() * displaySettings->GetPaperWhiteNits();
	}
	
	if (tonemappingRS)
	{
		data.Tonemapping.TonemapperIdx = (int)tonemappingRS->GetTonemapper();
		data.Tonemapping.PaperWhiteNits = displaySettings->GetPaperWhiteNits();
	}
}

void alm::fw::FrameworkApp::ShowArrow(const gfx::Transform& transform)
{
	// Lazy load
	if (!m_ArrowMeshY.is_valid())
	{
		auto importResult = alm::gfx::ImportGlTF("arrowY.gltf", m_DeviceManager.get());
		if (!importResult)
		{
			LOG_ERROR(importResult.error());
			return;
		}

		m_ArrowMeshY = m_Scene->GetSceneGraph()->GetRoot()->AddChild(std::move(*importResult));

		// Change material domain so it does not write de z-buffer
		for (auto walker = gfx::SceneGraph::Walker{ m_ArrowMeshY.get() }; walker; walker.Next())
		{
			auto node = *walker;
			if (node->GetLeaf() && node->GetLeaf()->GetType() == gfx::SceneGraphLeaf::Type::MeshInstance)
			{
				auto meshInstance = alm::checked_pointer_cast<gfx::MeshInstance>(node->GetLeaf());
				auto* mat = meshInstance->GetMesh()->GetMaterial();
				mat->Domain = gfx::MaterialDomain::AlphaBlended;
			}
		}
	}

	for (auto walker = gfx::SceneGraph::Walker{ m_ArrowMeshY.get() }; walker; walker.Next())
	{
		auto node = *walker;
		if (node->GetLeaf())
		{
			node->GetLeaf()->SetVisible(true);
		}
	}

	m_ArrowMeshY->SetLocalTransform(transform);
}

void alm::fw::FrameworkApp::HideArrow()
{
	if (m_ArrowMeshY)
	{
		if (!m_ArrowMeshY.is_valid())
		{
			m_ArrowMeshY.reset();
			return;
		}
		for (auto walker = gfx::SceneGraph::Walker{ m_ArrowMeshY.get() }; walker; walker.Next())
		{
			auto node = *walker;
			if (node->GetLeaf())
			{
				node->GetLeaf()->SetVisible(false);
			}
		}
	}
}

void alm::fw::FrameworkApp::ShowNormal(const uint2& screenPos)
{
	auto* renderGraph = m_MainRenderView->GetRenderGraph().get();

	const auto viewport = m_MainRenderView->GetBackbufferViewport();
	const int2 vpPosI = glm::clamp(int2{ screenPos } - int2{ viewport.first },
		int2{ 0 }, int2{ viewport.second } - int2{ 1 });
	const uint2 vpPos{ vpPosI };

	auto gBuffer2TexHandle = renderGraph->GetTextureHandle("GBuffer2");

	if (!gBuffer2TexHandle)
	{
		LOG_ERROR("Could not find \"GBuffer2\" texture in the render graph.");
		return;
	}

	auto linearDepthTexHandle = renderGraph->GetTextureHandle("LinearDepth");
	if (!linearDepthTexHandle)
	{
		LOG_ERROR("Could not find \"LinearDepth\" texture in the render graph.");
		return;
	}

	const rhi::TextureDesc& gBuffer2TexDesc = renderGraph->GetTexture(gBuffer2TexHandle)->GetDesc();
	const rhi::TextureDesc& linearDepthTexDesc = renderGraph->GetTexture(linearDepthTexHandle)->GetDesc();
	
	assert(gBuffer2TexDesc.width == linearDepthTexDesc.width && gBuffer2TexDesc.height == linearDepthTexDesc.height);
	assert(gBuffer2TexDesc.format == rhi::Format::RGBA16_FLOAT);
	assert(linearDepthTexDesc.format == rhi::Format::R32_FLOAT);

	if (!m_GBuffer2ViewTicket)
	{
		m_GBuffer2ViewTicket = renderGraph->RequestBufferView(
			gfx::GBuffersRenderStage::StaticType(), gfx::RenderGraph::AccessMode::Write, gBuffer2TexHandle);
		if (!m_GBuffer2ViewTicket)
		{
			LOG_ERROR("Failed to request GBuffer2 view ticket");
			return;
		}
	}
	if (!m_LinearDepthViewTicket)
	{
		m_LinearDepthViewTicket = renderGraph->RequestBufferView(
			gfx::LinearizeDepthRenderStage::StaticType(), gfx::RenderGraph::AccessMode::Write, linearDepthTexHandle);
		if (!m_LinearDepthViewTicket)
		{
			LOG_ERROR("Failed to request LinearDepth view ticket");
			return;
		}
	}

	float3 normal = { 0.f, 0.f, 0.f };
	bool validNormal = false;
	float3 worldPos = { 0.f, 0.f, 0.f };
	bool validPos = false;

	alm::rhi::BufferHandle gBuffer2Buffer = renderGraph->GetBufferViewBuffer(m_GBuffer2ViewTicket);
	alm::rhi::BufferHandle linearDepthBuffer = renderGraph->GetBufferViewBuffer(m_LinearDepthViewTicket);
	if (gBuffer2Buffer && linearDepthBuffer)
	{
		// Get normal
		{
			alm::rhi::SubresourceCopyableRequirements copyReq = m_DeviceManager->GetDevice()->GetSubresourceCopyableRequirements(
				gBuffer2TexDesc, 0, 0);

			char* gBufferData = (char*)gBuffer2Buffer->Map();
			gBufferData += copyReq.offset;
			gBufferData += vpPos.y * copyReq.rowStride;
			gBufferData += vpPos.x * sizeof(short4);

			ushort4 pixelData = *(ushort4*)gBufferData;
			gBuffer2Buffer->Unmap();
			
			if (pixelData.x != 0 || pixelData.y != 0)
			{
				float2 encodedNormal = { HalfToFloat(pixelData.x), HalfToFloat(pixelData.y) };
				normal = DecodeNormal(encodedNormal);
				float4x4 invCamViewMatrix = glm::inverse(m_MainRenderView->GetCamera()->GetViewMatrix());
				normal = invCamViewMatrix * float4{ normal.x, normal.y, normal.z, 0.f };
				normal = glm::normalize(normal);

				validNormal = true;
			}
		}

		// Get world pos
		{
			alm::rhi::SubresourceCopyableRequirements copyReq = m_DeviceManager->GetDevice()->GetSubresourceCopyableRequirements(
				linearDepthTexDesc, 0, 0);

			char* linearDepthData = (char*)linearDepthBuffer->Map();
			linearDepthData += copyReq.offset;
			linearDepthData += vpPos.y * copyReq.rowStride;
			linearDepthData += vpPos.x * sizeof(float);
			linearDepthBuffer->Unmap();

			float depth = *(float*)linearDepthData;

			worldPos = m_MainRenderView->GetCamera()->ScreenToWorldPos(
				vpPos, depth, uint2{ linearDepthTexDesc.width, linearDepthTexDesc.height });

			validPos = true;
		}
	}

	if (validNormal && validPos)
	{
		gfx::Transform transform;
		transform.SetTranslation(worldPos);
		transform.SetRotation(glm::rotation(float3{ 0.f, 1.f, 0.f }, normal));
		transform.SetScale(float3{ m_ArrowMeshScale });

		ShowArrow(transform);
	}

	m_FrameworkUI->AddBottomBarText(std::format("Normal: {{{:1.1f}, {:1.1f}, {:1.1f}}}", normal.x, normal.y, normal.z));
	m_FrameworkUI->AddBottomBarText(std::format("Pos: {{{:1.1f}, {:1.1f}, {:1.1f}}}", worldPos.x, worldPos.y, worldPos.z));
}

void alm::fw::FrameworkApp::HideNormal()
{
	HideArrow();
}

void alm::fw::FrameworkApp::SetSun(alm::weak<alm::gfx::SceneDirectionalLight> sunLight)
{
	m_Scene->GetAtmosphereConfig()->Sun = sunLight;
	RefreshUIData();
}

alm::weak<alm::gfx::SceneDirectionalLight> alm::fw::FrameworkApp::CreateSun(const std::string& name)
{
	// Create leaf
	auto light = alm::make_unique_with_weak<alm::gfx::SceneDirectionalLight>();
	// Create node
	auto node = alm::make_unique_with_weak<alm::gfx::SceneGraphNode>();
	node->SetName(name.empty() ? "<generated_sun>" : name.c_str());
	alm::weak<alm::gfx::SceneDirectionalLight> sunLeaf = node->SetLeaf(std::move(light));
	// Add to the scene
	m_Scene->GetSceneGraph()->GetRoot()->AddChild(std::move(node));
	// Refresh graph
	m_Scene->RefreshSceneGraph();

	// Assign to atmos
	m_Scene->GetAtmosphereConfig()->Sun = sunLeaf;

	// Set light direction (from UI settings)
	auto& data = m_FrameworkUI->FrameworkData;
	{
		sunLeaf->SetShadowsEnabled(true);
		float3 dir = ElevationAzimuthRadToDir(
			glm::radians(data.SunParams.ElevationDeg), glm::radians(data.SunParams.AzimuthDeg));
		sunLeaf->SetDirection(dir);
		sunLeaf->SetIlluminance(data.SunParams.Illuminance);
		sunLeaf->SetAngularSizeDeg(data.SunParams.AngularSizeDeg);
		sunLeaf->SetColor(data.SunParams.Color);
	}

	return sunLeaf;
}

void alm::fw::FrameworkApp::UpdateRenderStagesState()
{
	if (!m_FrameworkUI)
		return;

	auto& fwData = m_FrameworkUI->FrameworkData;
	auto renderGraph = m_MainRenderView->GetRenderGraph();
	const alm::gfx::LightingMode lm = m_Scene->GetLightingMode();

	auto simpleSkyRS = renderGraph->GetRenderStage<gfx::SimpleSkyRenderStage>();
	auto cubemapSkyRS = renderGraph->GetRenderStage<gfx::CubemapSkyRenderStage>();
	auto cloudsSMRS = renderGraph->GetRenderStage<alm::gfx::CloudsShadowmapRenderStage>();
	auto atmosSkyRS = renderGraph->GetRenderStage<alm::gfx::AtmosSkyRenderStage>();
	auto cloudsRS = renderGraph->GetRenderStage<alm::gfx::CloudsRenderStage>();
	auto shadowmapRS = renderGraph->GetRenderStage<gfx::ShadowmapRenderStage>();

	const bool atmosMode = (lm == alm::gfx::LightingMode::Atmosphere);
	const bool envMode = (lm == alm::gfx::LightingMode::Environment);

	const bool hasSimpleSky = simpleSkyRS != nullptr;

	// The lighting mode constrains the valid sky sources; coerce invalid combos
	if (envMode && fwData.SkySourceOption != alm::gfx::SkySource::Cubemap)
		fwData.SkySourceOption = alm::gfx::SkySource::Cubemap;
	else if (atmosMode && fwData.SkySourceOption == alm::gfx::SkySource::Cubemap)
		fwData.SkySourceOption = hasSimpleSky ? alm::gfx::SkySource::Simple : alm::gfx::SkySource::Atmos;

	const bool useSimpleSky = atmosMode && (fwData.SkySourceOption == alm::gfx::SkySource::Simple);
	const bool useAtmosSky = atmosMode && (fwData.SkySourceOption == alm::gfx::SkySource::Atmos);
	const bool useCubemapSky = envMode && (fwData.SkySourceOption == alm::gfx::SkySource::Cubemap);
	const bool shadows = atmosMode && fwData.ShadowmapEnabled && !m_DeviceManager->GlobalIlluminationEnabled();

	if (simpleSkyRS)
		simpleSkyRS->SetEnabled(useSimpleSky);
	if (atmosSkyRS)
		atmosSkyRS->SetEnabled(useAtmosSky);
	if (cloudsRS)
		cloudsRS->SetEnabled(useAtmosSky && fwData.CloudsEnabled);
	if (cubemapSkyRS)
		cubemapSkyRS->SetEnabled(useCubemapSky);
	if (cloudsSMRS)
		cloudsSMRS->SetEnabled(useAtmosSky && fwData.CloudsEnabled && fwData.CloudsShadowsEnabled);
	if (shadowmapRS)
		shadowmapRS->SetEnabled(shadows);

	m_MainRenderView->SetShadowmapEnabled(shadows);
}

alm::gfx::RenderStageTypeID alm::fw::FrameworkApp::GetUIRenderStageType() const
{ 
	return alm::fw::FrameworkUI::StaticType(); 
}

bool alm::fw::FrameworkApp::InitInternal()
{
	LOG_INFO("Parsing startup arguments...");

	const bool vSync = GetStartupArgBool("vsync").value_or(true);
	const int fpsCap = GetStartupArgInt("fps_cap").value_or(0);
	const bool graphicsDebug = GetStartupArgBool("gd").value_or(false);
	const bool shadersDebug = GetStartupArgBool("shaders_debug").value_or(false);
	const bool dred = GetStartupArgBool("dred").value_or(false);
	const bool gpuDriven = GetStartupArgBool("gpu_driven").value_or(true);
	const int displayID = GetStartupArgInt("display_id").value_or(-1);
	const bool scRGB = GetStartupArgBool("scrgb").value_or(false);
	const bool globalIllumination = GetStartupArgBool("gi").value_or(false);

	LOG_INFO("   vsync:         {}", vSync);
	LOG_INFO("   fps_cap:       {}", fpsCap);
	LOG_INFO("   gd:            {}", graphicsDebug);
	LOG_INFO("   shaders_debug: {}", shadersDebug);
	LOG_INFO("   dred:          {}", dred);
	LOG_INFO("   gpu_driven:    {}", gpuDriven);
	LOG_INFO("   display_id:    {}", displayID);
	LOG_INFO("   scrgb:			{}", scRGB);
	LOG_INFO("   gi:            {}", globalIllumination);
	LOG_INFO("   console_log:	{}", GetStartupArgBool("console_log").value_or(false));

	LOG_INFO("Init SDL...");
	{
		// Initialize SDL
		if (!SDL_Init(SDL_INIT_VIDEO))
		{
			LOG_FATAL("Error initializing SDL.");
			return false; // Initialization failed
		}
	}
	LOG_INFO("Init SDL: Done");

	LOG_INFO("Enumerating displays...");
	auto displays = alm::gfx::DisplaySettings::EnumerateDisplays();
	for (const auto& d : displays)
	{
		LOG_INFO("\t\"{}\", ID {}, {}x{} {}Hz, Primary: {}",
			d.Name, d.ID, d.Width, d.Height, d.RefreshRate, d.IsPrimary ? "YES" : "NO");
	}

	int displayIdx = -1;
	if(displayID != -1)
	{
		for (int i = 0; i < displays.size(); ++i)
		{
			if (displays[i].ID == displayID)
			{
				displayIdx = i;
				break;
			}
		}
		if (displayIdx == -1)
		{
			LOG_WARNING("Could not find display with ID '{}'. Fallback to primary display.", displayID);
		}
	}
	if (displayIdx == -1)
	{
		for (int i = 0; i < displays.size(); ++i)
		{
			if (displays[i].IsPrimary)
			{
				displayIdx = i;
				break;
			}
		}
	}
	if (displayIdx == -1)
	{
		LOG_ERROR("Could not find primary display.");
		return false;
	}

	LOG_INFO("Creating SDL Window...");
	{
		// Create a window
		m_Window = SDL_CreateWindow(m_Name.c_str(), 1920, 1080, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
		if (!m_Window)
		{
			SDL_Quit();
			return false; // Window creation failed
		}

		SDL_SetWindowPosition(
			m_Window,
			SDL_WINDOWPOS_CENTERED_DISPLAY(displays[displayIdx].ID),
			SDL_WINDOWPOS_CENTERED_DISPLAY(displays[displayIdx].ID)
		);

		// Assign icon		
		SDL_Surface* iconSurface = SDL_LoadPNG("icon.png");
		if (iconSurface)
		{
			SDL_SetWindowIcon(m_Window, iconSurface);
			SDL_DestroySurface(iconSurface);
		}

		SDL_ShowWindow(m_Window);
	}
	LOG_INFO("Creating SDL Window: Done");

	LOG_INFO("Init device manager...");
	{
		m_DeviceManager = std::unique_ptr<alm::gfx::DeviceManager>{ alm::gfx::DeviceManager::Create(alm::gfx::GraphicsAPI::D3D12) };
		alm::gfx::DeviceManager::DeviceParams initParams{
			.WindowHandle = m_Window,
			.DebugRuntime = graphicsDebug,
			.GPUValidation = graphicsDebug,
			.EnableDRED = dred,
			.VSyncEnabled = vSync,
			.FPSCap = fpsCap,
			.ShadersDebug = shadersDebug,
			.GPUDriven = gpuDriven,
			.GlobalIllumination = globalIllumination,
			.scRGB = scRGB,
			.ForceSDR = false,
		};
		alm::gfx::DeviceManager::InitResult result = m_DeviceManager->Init(initParams);

		// Raytracing requires SM 6.6 + DXR; degrade to non-raytracing
		if (result == alm::gfx::DeviceManager::InitResult::RayTracingNotSupported)
		{
			LOG_WARNING("Raytracing not supported on this hardware. Falling back to non-raytracing.");
			initParams.GlobalIllumination = false;
			result = m_DeviceManager->Init(initParams);
		}

		// GPU-driven requires SM 6.8 + ExtendedCommandInfo; degrade to CPU culling once
		if (result == alm::gfx::DeviceManager::InitResult::GPUDrivenNotSupported)
		{
			LOG_WARNING("GPU Driven not supported on this hardware. Falling back to CPU culling.");
			initParams.GPUDriven = false;
			result = m_DeviceManager->Init(initParams);
		}

		if (result != alm::gfx::DeviceManager::InitResult::Succeeded)
		{
			const char* reason = nullptr;
			switch (result)
			{
			case alm::gfx::DeviceManager::InitResult::BindlessNotSupported:
				reason = "Bindless not supported. Shader Model 6.6 required."; break;
			case alm::gfx::DeviceManager::InitResult::GPUDrivenNotSupported:
				reason = "GPU Driven not supported. Shader Model 6.8 required."; break;
			default:
				reason = "Undefined";
			}

			LOG_ERROR("Failed to init device, reason: {}", reason);
			return false;
		}
	}
	LOG_INFO("Init device manager: Done");

	// Reset window title
	std::string windowTitle = m_Name + " - " + m_DeviceManager->GetBackEndHWName();
	SDL_SetWindowTitle(m_Window, windowTitle.c_str());

	// Init ImGui
	{
		ImGui::CreateContext();
		ImPlot::CreateContext();

		ImGuiIO& io = ImGui::GetIO();
		io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
		io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

		ImGui::StyleColorsDark();

		ImGuiStyle& style = ImGui::GetStyle();
		//style.ScaleAllSizes(1.0f);			// Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
		//style.FontScaleDpi = 1.0f;			// Set initial font scale. (using io.ConfigDpiScaleFonts=true makes this unnecessary. We leave both here for documentation purpose)
		//io.ConfigDpiScaleFonts = true;		// [Experimental] Automatically overwrite style.FontScaleDpi in Begin() when Monitor DPI changes. This will scale fonts but _NOT_ scale sizes/padding for now.
		//io.ConfigDpiScaleViewports = true;	// [Experimental] Scale Dear ImGui and Platform Windows when Monitor DPI changes.

		if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
		{
			style.WindowRounding = 0.0f;
			style.Colors[ImGuiCol_WindowBg].w = 1.0f;
		}

		ImGui_ImplSDL3_InitForOther(m_Window);
	}

	// Our scene
	m_Scene = alm::make_unique_with_weak<alm::gfx::Scene>("DefaultScene", m_DeviceManager.get());

	// Or main camera
	m_MainCamera = std::make_shared<alm::gfx::Camera>();
	int windowWidth, windowHeight;
	SDL_GetWindowSize(m_Window, (int*)&windowWidth, (int*)&windowHeight);
	m_MainCamera->SetPosition({ 0.f, 0.f, 5.f });

	// Create main RenderView
	m_MainRenderView = alm::make_unique_with_weak<alm::gfx::RenderView>(m_DeviceManager.get(), "Main view");
	m_MainRenderView->SetScene(m_Scene.get_weak());
	m_MainRenderView->SetCamera(m_MainCamera);

	InitRenderStages();

	if (m_ImGuiRS)
	{
		alm::gfx::InitImGuiViewportsRenderer(m_ImGuiRS, m_DeviceManager.get());
	}

	m_DeviceManager->RegisterRenderView(m_MainRenderView.get_weak());

	return true;
}

void alm::fw::FrameworkApp::ShutdownInternal()
{
	m_MainCamera.reset();
	m_MainRenderView.reset();
	m_Scene.reset();

	ImGui::DestroyPlatformWindows();
	alm::gfx::ReleaseImGuiViewportsRenderer();
	ImGui_ImplSDL3_Shutdown();

	ImPlot::DestroyContext();
	ImGui::DestroyContext();

	m_DeviceManager->Shutdown();

	SDL_DestroyWindow(m_Window);
	SDL_Quit();
}

void alm::fw::FrameworkApp::InitRenderStages()
{
	if (m_RenderStageSetMode == RenderStageSetMode::None)
		return;

	if (m_RenderStageSetMode == RenderStageSetMode::User)
	{
		m_ImGuiRS = UserInitRenderStages();
		return;
	}

	// Lets create a default set of render stages

	std::shared_ptr<gfx::GPUCullingRenderStage> gpuCullingRS;
	std::shared_ptr<gfx::SimpleSkyRenderStage> simpleSkyRS;
	std::shared_ptr<gfx::CubemapSkyRenderStage> cubemapSkyRS;
	std::shared_ptr<gfx::AtmosSkyRenderStage> atmosSkyRS;
	std::shared_ptr<gfx::CloudsRenderStage> cloudsRS;
	std::shared_ptr<gfx::CloudsShadowmapRenderStage> cloudsSMRS;
	std::shared_ptr<gfx::RenderStage> deferredLightingRS;

	if (m_DeviceManager->GPUDrivenEnabled())
	{
		gpuCullingRS = gfx::RenderStageFactory::CreateShared<gfx::GPUCullingRenderStage>();
	}
	auto shadowmapRS = gfx::RenderStageFactory::CreateShared<gfx::ShadowmapRenderStage>();
	auto depthPrepassRS = gfx::RenderStageFactory::CreateShared<gfx::DepthPrepassRenderStage>();
	auto linearizeDepthRS = gfx::RenderStageFactory::CreateShared<gfx::LinearizeDepthRenderStage>();
	auto SSAORS = gfx::RenderStageFactory::CreateShared<gfx::SSAORenderStage>();
	auto GBuffersRS = gfx::RenderStageFactory::CreateShared<gfx::GBuffersRenderStage>();

	if(m_DeviceManager->GlobalIlluminationEnabled())
		deferredLightingRS = gfx::RenderStageFactory::CreateShared<gfx::RTDeferredLightingRenderStage>();
	else
		deferredLightingRS = gfx::RenderStageFactory::CreateShared<gfx::DeferredLightingRenderStage>();
	auto matChannelDebugRS = gfx::RenderStageFactory::CreateShared<gfx::MaterialChannelDebugRenderStage>();

	auto WBOITAccumRS = gfx::RenderStageFactory::CreateShared<alm::gfx::WBOITAccumRenderStage>();
	auto transmissiveRS = gfx::RenderStageFactory::CreateShared<alm::gfx::TransmissiveRenderStage>();
	auto WBOITResolveRS = gfx::RenderStageFactory::CreateShared<alm::gfx::WBOITResolveRenderStage>();
	auto exposureRS = gfx::RenderStageFactory::CreateShared<alm::gfx::ExposureRenderStage>();
	auto bloomRS = gfx::RenderStageFactory::CreateShared<alm::gfx::BloomRenderStage>();
	auto toneMappingRS = gfx::RenderStageFactory::CreateShared<alm::gfx::ToneMappingRenderStage>();
	auto gridRS = gfx::RenderStageFactory::CreateShared<alm::gfx::GridRenderStage>();
	auto debugRS = gfx::RenderStageFactory::CreateShared<alm::gfx::DebugRenderStage>();
	auto outlineRS = gfx::RenderStageFactory::CreateShared<alm::gfx::ObjectOutlineRenderStage>();
	auto wireframeRS = gfx::RenderStageFactory::CreateShared<alm::gfx::WireframeRenderStage>();
	auto compositeRS = gfx::RenderStageFactory::CreateShared<alm::gfx::CompositeRenderStage>();

	switch (m_RenderStageSetMode)
	{
	case RenderStageSetMode::Default_SimpleSky:
		simpleSkyRS = gfx::RenderStageFactory::CreateShared<gfx::SimpleSkyRenderStage>();
		break;
	case RenderStageSetMode::Default_CubemapSky:
		cubemapSkyRS = gfx::RenderStageFactory::CreateShared<gfx::CubemapSkyRenderStage>();
		// TODO: We need a default texture
		break;
	case RenderStageSetMode::Default_FullAtmos:
		cloudsSMRS = alm::gfx::RenderStageFactory::CreateShared<alm::gfx::CloudsShadowmapRenderStage>();
		atmosSkyRS = alm::gfx::RenderStageFactory::CreateShared<alm::gfx::AtmosSkyRenderStage>();
		cloudsRS = alm::gfx::RenderStageFactory::CreateShared<alm::gfx::CloudsRenderStage>();
		break;
	case RenderStageSetMode::Default_All:
		simpleSkyRS = gfx::RenderStageFactory::CreateShared<gfx::SimpleSkyRenderStage>();
		cubemapSkyRS = gfx::RenderStageFactory::CreateShared<gfx::CubemapSkyRenderStage>();
		cloudsSMRS = alm::gfx::RenderStageFactory::CreateShared<alm::gfx::CloudsShadowmapRenderStage>();
		atmosSkyRS = alm::gfx::RenderStageFactory::CreateShared<alm::gfx::AtmosSkyRenderStage>();
		cloudsRS = alm::gfx::RenderStageFactory::CreateShared<alm::gfx::CloudsRenderStage>();
		break;
	}

	std::shared_ptr<alm::gfx::ImGuiRenderStage> ImGuiRS;
	if (GetUIRenderStageType() != gfx::RenderStageType_None)
	{
		auto userUI = gfx::RenderStageFactory::CreateShared(GetUIRenderStageType());
		ImGuiRS = std::dynamic_pointer_cast<alm::gfx::ImGuiRenderStage>(std::move(userUI));
	}
	else
	{
		ImGuiRS = gfx::RenderStageFactory::CreateShared<alm::gfx::ImGuiRenderStage>();
	}

	// Add stages to render graph.
	alm::gfx::RenderGraph* renderGraph = m_MainRenderView->GetRenderGraph().get();
	std::vector< std::shared_ptr<alm::gfx::RenderStage>> renderStagesList = {
		gpuCullingRS,
		shadowmapRS,
		depthPrepassRS,
		linearizeDepthRS,
		GBuffersRS,
		SSAORS,
		cloudsSMRS,
		deferredLightingRS,
		matChannelDebugRS,
		simpleSkyRS,
		cubemapSkyRS,
		atmosSkyRS,
		cloudsRS,
		transmissiveRS,
		WBOITAccumRS,
		WBOITResolveRS,
		exposureRS,
		bloomRS,
		toneMappingRS,
		gridRS,
		debugRS,
		outlineRS,
		ImGuiRS,
		compositeRS,
		wireframeRS };
	// Remove the null ones
	std::erase_if(renderStagesList, [](const auto& sp) { return !sp; });

	renderGraph->SetRenderStages(renderStagesList);

	// Define default render mode.
	std::vector<alm::gfx::RenderStage*> defaultRenderMode = {
		gpuCullingRS.get(),
		shadowmapRS.get(),
		depthPrepassRS.get(),
		linearizeDepthRS.get(),
		GBuffersRS.get(),
		SSAORS.get(),
		cloudsSMRS.get(),
		deferredLightingRS.get(),
		matChannelDebugRS.get(),
		simpleSkyRS.get(),
		cubemapSkyRS.get(),
		atmosSkyRS.get(),
		cloudsRS.get(),
		transmissiveRS.get(),
		WBOITAccumRS.get(),
		WBOITResolveRS.get(),
		exposureRS.get(),
		bloomRS.get(),
		toneMappingRS.get(),
		gridRS.get(),
		debugRS.get(),
		outlineRS.get(),
		ImGuiRS.get(),
		compositeRS.get() };
	// Remove the null ones
	std::erase_if(defaultRenderMode, [](const auto& p) { return !p; });
	renderGraph->SetRenderMode("Default", defaultRenderMode);

	// Define wireframe render mode
	std::vector<alm::gfx::RenderStage*> wireframeRenderMode = {
		gpuCullingRS.get(),
		depthPrepassRS.get(),
		wireframeRS.get(),
		gridRS.get(),
		debugRS.get(),
		outlineRS.get(),
		ImGuiRS.get(),
		compositeRS.get() };
	std::erase_if(wireframeRenderMode, [](const auto& p) { return !p; });
	renderGraph->SetRenderMode("Wireframe", wireframeRenderMode);

	m_ImGuiRS = std::dynamic_pointer_cast<alm::gfx::ImGuiRenderStage>(ImGuiRS);
	if (m_ImGuiRS)
	{
		m_FrameworkUI = dynamic_cast<alm::fw::FrameworkUI*>(m_ImGuiRS.get());
	}

	// Set lighting model
	const bool hasSimpleSky = simpleSkyRS != nullptr;
	const bool hasAtmosSky = atmosSkyRS != nullptr;
	const bool hasEnv = cubemapSkyRS != nullptr;
	m_Scene->SetLightingMode((hasSimpleSky || hasAtmosSky) ? alm::gfx::LightingMode::Atmosphere
		: (hasEnv ? alm::gfx::LightingMode::Environment : alm::gfx::LightingMode::Atmosphere));

	// Normalize the sky source preference to what the stage set provides
	if (m_FrameworkUI)
	{
		auto& fwData = m_FrameworkUI->FrameworkData;
		if (hasSimpleSky)
			fwData.SkySourceOption = alm::gfx::SkySource::Simple;
		else if (hasAtmosSky)
			fwData.SkySourceOption = alm::gfx::SkySource::Atmos;
		else if (hasEnv)
			fwData.SkySourceOption = alm::gfx::SkySource::Cubemap;
	}

	UpdateRenderStagesState();
}

void alm::fw::FrameworkApp::MainLoop()
{
	bool requestQuit = false;
	auto appStartTime = std::chrono::steady_clock::now();
	auto lastTime = appStartTime;
	auto fpsLastTime = appStartTime;
	uint32_t fpsFrameCount = 0;
	// Idle measured inside Render of iteration N is contained in the elapsed time measured at iteration N + 1
	float cpuIdleMs = 0.f;

	while (!requestQuit)
	{
		ZoneScopedN("Main Loop");

		const auto currentTime = std::chrono::steady_clock::now();
		const std::chrono::duration<double> totalDuration = currentTime - appStartTime;
		const double totalSec = totalDuration.count();
		const std::chrono::duration<float> elapsedDuration = currentTime - lastTime;
		const float elapsedSec = elapsedDuration.count();
		lastTime = currentTime;

		// Update timers
		{
			m_CPUTimeMilliSec = elapsedSec * 1000;
			m_CPUIdleTimeMilliSec = cpuIdleMs;

			m_GPUTimeMilliSec = (std::max)(m_DeviceManager->GetGPUFrameTime(), 0.f);

			std::chrono::duration<float> fpsElapsed = currentTime - fpsLastTime;
			if (fpsElapsed.count() > 1.0f)
			{
				m_FPS = fpsFrameCount / fpsElapsed.count();
				fpsFrameCount = 0;
				fpsLastTime = currentTime;
			}
		}

		// Input
		const bool* keyboardState = SDL_GetKeyboardState(nullptr);
		const bool ctrlPressed = keyboardState[SDL_SCANCODE_LCTRL] || keyboardState[SDL_SCANCODE_RCTRL];

		float mouseX, mouseY;
		SDL_MouseButtonFlags mouseButtonFlags = SDL_GetMouseState(&mouseX, &mouseY) & SDL_BUTTON_LEFT;
		const bool mouseLeftPressed = mouseButtonFlags & SDL_BUTTON_LEFT;
		const bool mouseRightPressed = mouseButtonFlags & SDL_BUTTON_RIGHT;

		const bool requestShowNormal = ctrlPressed && mouseLeftPressed;

		bool forwardEvent = true;
		forwardEvent &= !requestShowNormal;

		SDL_Event event;
		while (SDL_PollEvent(&event))
		{
			ImGui_ImplSDL3_ProcessEvent(&event);

			switch (event.type)
			{
			case SDL_EVENT_MOUSE_WHEEL:
				if (requestShowNormal)
				{
					float magnitude = powf(10.f, floorf(log10f(m_ArrowMeshScale)));
					m_ArrowMeshScale += event.wheel.y * magnitude;
					m_ArrowMeshScale = std::max(m_ArrowMeshScale, 0.01f);
				};
				break;

			case SDL_EVENT_QUIT:
				requestQuit = true;
				forwardEvent = false;
				break;

			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				if (event.window.windowID == SDL_GetWindowID(m_Window))
				{
					requestQuit = true;
				}
				forwardEvent = false;
				break;
			}

			const ImGuiIO& io = ImGui::GetIO();
			forwardEvent &= !io.WantCaptureMouse;

			if (forwardEvent)
			{
				OnSDLEvent(event);
			}
		}

		if (requestShowNormal)
		{
			ShowNormal({ mouseX, mouseY });
		}
		else
		{
			HideNormal();
		}

		if (Update(elapsedSec) == false)
		{
			requestQuit = true;
		}

		// Scene update
		m_Scene->Update(elapsedSec);

		// Update UI
		if (m_FrameworkUI)
		{
			m_FrameworkUI->SetRenderStats(m_FPS, m_CPUTimeMilliSec, m_CPUIdleTimeMilliSec, m_GPUTimeMilliSec);
		}

		auto windowResized = m_DeviceManager->UpdateWindowSize();
		if (windowResized.first)
		{
			m_MainRenderView->OnBackbufferResize(windowResized.second, m_DeviceManager->GetWindowDimensions());
		}

		// Update render viewport. Don't do if we have jsut resized de viewport, since the GetCentralViewport returns a stale coords
		if (m_FrameworkUI && !windowResized.first)
		{
			auto vp = m_FrameworkUI->GetCentralViewport();
			if (vp)
			{
				m_MainRenderView->SetBackbufferViewport(vp->first, vp->second);
			}
			else
			{
				m_MainRenderView->ResetBackbufferViewport();
			}
		}

		gfx::MouseState mouseState{
			.pos = { mouseX, mouseY },
			.leftButton = mouseButtonFlags & SDL_BUTTON_LEFT ? true : false,
			.rightButton = mouseButtonFlags & SDL_BUTTON_RIGHT ? true : false
		};

		// Sync engine state into the UI data before the widgets are built, so edits
		// done outside the settings windows (e.g. the World Outliner sun properties)
		// are reflected on the sliders instead of being overwritten by stale values.
		RefreshUIData();

		auto renderResult = m_DeviceManager->Render(totalSec, elapsedSec, mouseState);
		cpuIdleMs = renderResult.cpuIdleMs;

		// Apply UI settings
		if(m_FrameworkUI)
		{
			alm::gfx::RenderGraph* renderGraph = m_MainRenderView->GetRenderGraph().get();
			auto debugRS = renderGraph->GetRenderStage<gfx::DebugRenderStage>();
	auto shadowmapRS = renderGraph->GetRenderStage<alm::gfx::ShadowmapRenderStage>();
	auto deferredLighting = renderGraph->GetRenderStage<alm::gfx::DeferredLightingRenderStage>();
	auto rtDeferredLighting = renderGraph->GetRenderStage<alm::gfx::RTDeferredLightingRenderStage>();
	auto matChannelDebugRS = renderGraph->GetRenderStage<alm::gfx::MaterialChannelDebugRenderStage>();
			auto simpleSkyRS = renderGraph->GetRenderStage<alm::gfx::SimpleSkyRenderStage>();
			auto cubemapSkyRS = renderGraph->GetRenderStage<alm::gfx::CubemapSkyRenderStage>();
			auto atmosSkyRS = renderGraph->GetRenderStage<alm::gfx::AtmosSkyRenderStage>();
			auto cloudsRS = renderGraph->GetRenderStage<alm::gfx::CloudsRenderStage>();
			//auto lightingRS = renderGraph->GetRenderStage<alm::gfx::DeferredLightingRenderStage>();
			auto SSAORS = renderGraph->GetRenderStage<alm::gfx::SSAORenderStage>();
			auto exposureRS = renderGraph->GetRenderStage<alm::gfx::ExposureRenderStage>();
			auto tonemappingRS = renderGraph->GetRenderStage<alm::gfx::ToneMappingRenderStage>();
			auto compositeRS = renderGraph->GetRenderStage<alm::gfx::CompositeRenderStage>();
			auto& data = m_FrameworkUI->FrameworkData;
			gfx::AtmosphereConfig* atmos = m_Scene->GetAtmosphereConfig();

			if (!data.RequestedRenderMode.empty())
			{
				renderGraph->SetActiveRenderMode(data.RequestedRenderMode);
				data.RequestedRenderMode.clear();
			}

			debugRS->ShowRenderBBoxes(alm::gfx::SceneContentType::Meshes, data.Debug.ShowMeshBBoxes);
			debugRS->ShowRenderBBoxes(alm::gfx::SceneContentType::SpotLights, data.Debug.ShowLightBBoxes);
			debugRS->ShowHeightmapsBBoxes(data.Debug.ShowHeightmapBBoxes);

			if (shadowmapRS->GetSize() != data.ShadowmapSize)
				shadowmapRS->SetSize(data.ShadowmapSize);

			if (data.SunParamsUpdated && atmos->Sun.is_valid())
			{
				atmos->SunLightEnabled = data.SunLightEnabled;
				atmos->Sun->SetDirection(ElevationAzimuthRadToDir(
					glm::radians(data.SunParams.ElevationDeg), glm::radians(data.SunParams.AzimuthDeg)));
				atmos->Sun->SetIlluminance(data.SunParams.Illuminance);
				atmos->Sun->SetAngularSizeDeg(data.SunParams.AngularSizeDeg);
				atmos->Sun->SetColor(data.SunParams.Color);

				data.SunParamsUpdated = false;
			}
			if (data.AmbientParamsUpdated)
			{
				atmos->Ambient = data.AmbientParams;
				data.AmbientParamsUpdated = false;
			}
			atmos->Sky = data.AtmosSkyParams;

			if (gfx::SceneIBL* sceneIBL = m_Scene->GetSceneIBL())
				sceneIBL->SetIntensity(data.IBLIntensity);

			if (simpleSkyRS)
			{
				simpleSkyRS->SetSkyParams(data.SimpleSkyParams);
			}

			if (cubemapSkyRS)
			{
				// TODO
			}

			if (atmosSkyRS)
			{
				atmosSkyRS->SetSimParams(data.AtmosSkySimParams);
			}

			if (cloudsRS)
			{
				cloudsRS->SetCloudsSimParams(data.CloudsSimParams);
				cloudsRS->SetRenderTargetDenominator(data.CloudsRTDenom);
			}

			// Material channel debug: the debug stage overrides the lighting output, so
			// the lighting stages are bypassed (not disabled - SceneColor ownership stays).
			const bool matDebugActive = (data.MatChannel != alm::gfx::DebugMaterialChannel::Disabled);
			if (matChannelDebugRS)
			{
				matChannelDebugRS->SetChannel(data.MatChannel);
				matChannelDebugRS->SetEnabled(matDebugActive);
			}
			if (deferredLighting)
				deferredLighting->SetBypassed(matDebugActive);
			if (rtDeferredLighting)
				rtDeferredLighting->SetBypassed(matDebugActive);

			if (SSAORS)
			{
				if(SSAORS->IsSSAOEnabled() != data.SSAO.Enabled)
					SSAORS->SetSSAOEnabled(data.SSAO.Enabled);
				SSAORS->SetRadius(data.SSAO.Radius);
				SSAORS->SetPower(data.SSAO.Power);
				SSAORS->SetBias(data.SSAO.Bias);
			}

			if (exposureRS)
			{
				exposureRS->SetMode((alm::gfx::ExposureRenderStage::Mode)data.Exposure.ModeIdx);
				exposureRS->SetEV100(data.Exposure.EV100);
				exposureRS->SetMinLogLuminance(data.Exposure.MinLogLuminance);
				exposureRS->SetLogLuminanceRange(data.Exposure.LogLuminanceRange);
				exposureRS->SetAdaptationUpSpeed(data.Exposure.AdaptationUpSpeed);
				exposureRS->SetAdaptationDownSpeed(data.Exposure.AdaptationDownSpeed);
				exposureRS->SetMiddleGray(0.18f * std::exp2(data.Exposure.CompensationStops));
			}

			if (tonemappingRS)
			{
				tonemappingRS->SetTonemappingEnabled(data.Tonemapping.Enabled);
				tonemappingRS->SetTonemapper((alm::gfx::ToneMappingRenderStage::Tonemapper)data.Tonemapping.TonemapperIdx);
			}
			m_DeviceManager->GetDisplaySettings()->SetPaperWhiteNits(data.Tonemapping.PaperWhiteNits);
		}
		UpdateRenderStagesState();

		fpsFrameCount++;

		FrameMark;
		std::this_thread::yield();
	}
}
