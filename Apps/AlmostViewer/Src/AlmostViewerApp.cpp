#include "Framework/FrameworkPCH.h"
#include "Framework/FrameworkApp.h"
#include "Framework/CameraController.h"
#include "UI/StructureUI.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/TextureCache.h"
#include "Gfx/RenderView.h"
#include "Gfx/RenderGraph.h"
#include "Gfx/RenderStages/ShadowmapRenderStage.h"
#include "Gfx/RenderStages/SSAORenderStage.h"
#include "Gfx/RenderStages/BloomRenderStage.h"
#include "Gfx/RenderStages/ToneMappingRenderStage.h"
#include "Gfx/RenderStages/CompositeRenderStage.h"
#include "Gfx/RenderStages/DebugRenderStage.h"
#include "Gfx/RenderStages/DeferredLightingRenderStage.h"
#include "Gfx/SceneImport.h"
#include "Gfx/Scene.h"
#include "Gfx/SceneGraph.h"
#include "Gfx/SceneLights.h"
#include "Gfx/Camera.h"
#include "Gfx/MeshInstance.h"
#include "Gfx/Material.h"
#include "Gfx/Mesh.h"
#include "Gfx/MaterialManager.h"
#include "Gfx/RenderStages/CubemapSkyRenderStage.h"
#include "Gfx/SceneIBL.h"
#include "Gfx/SceneCamera.h"
#include <SDL3/SDL.h>
#include <imgui/imgui_impl_sdl3.h>

class AlmostViewerApp : public alm::fw::FrameworkApp
{
public:

	AlmostViewerApp() : alm::fw::FrameworkApp{ "Almost Viewer", alm::fw::FrameworkApp::RenderStageSetMode::Default_All } {}
	~AlmostViewerApp() override = default;

	alm::weak<alm::gfx::SceneDirectionalLight> CreateOrSetSun(bool forceSun)
	{
		// If we already have a valid sun, do nothing
		if (m_Scene->GetAtmosphereConfig()->Sun.is_valid())
			return m_Scene->GetAtmosphereConfig()->Sun;

		auto node = m_Scene->GetSceneGraph()->GetRoot();

		const bool noDirLights = !alm::has_any_flag(node->GetContentFlags(), alm::gfx::SceneContentFlags::DirectionalLights);
		const bool noLights = noDirLights &&
			!alm::has_any_flag(node->GetContentFlags(), alm::gfx::SceneContentFlags::PointLights) &&
			!alm::has_any_flag(node->GetContentFlags(), alm::gfx::SceneContentFlags::SpotLights);

		const bool createSun = noLights || (noDirLights && forceSun);

		if (createSun)
		{
			return CreateSun();
		}
		else if(!noDirLights)
		{
			// Adopt the first directional light as the sun
			const auto& dirLights = m_Scene->GetSceneGraph()->GetSceneDirLights();
			assert(!dirLights.empty());
			
			auto* dirLight = *dirLights.begin();
			alm::weak<alm::gfx::SceneDirectionalLight> sunLightLeaf =
				alm::static_pointer_cast<alm::gfx::SceneDirectionalLight>(dirLight->GetNode()->GetLeaf());

			// Since this light is gonna be the Sun, make have shadows enabled
			sunLightLeaf->SetShadowsEnabled(true);
			SetSun(sunLightLeaf);

			return sunLightLeaf;
		}

		return {};
	}

	bool Initialize() override
	{
		alm::gfx::RenderGraph* renderGraph = m_MainRenderView->GetRenderGraph().get();

		m_UIRS = renderGraph->GetRenderStage<StructureUI>();
		m_ShadowmapRS = renderGraph->GetRenderStage<alm::gfx::ShadowmapRenderStage>();
		m_SimpleSkyRS = renderGraph->GetRenderStage<alm::gfx::SimpleSkyRenderStage>();
		m_SSAORS = renderGraph->GetRenderStage<alm::gfx::SSAORenderStage>();
		m_BloomRS = renderGraph->GetRenderStage<alm::gfx::BloomRenderStage>();
		m_TonemappingRS = renderGraph->GetRenderStage<alm::gfx::ToneMappingRenderStage>();
		m_CompositeRS = renderGraph->GetRenderStage<alm::gfx::CompositeRenderStage>();
		m_DebugRS = renderGraph->GetRenderStage<alm::gfx::DebugRenderStage>();
		m_LightingRS = renderGraph->GetRenderStage<alm::gfx::DeferredLightingRenderStage>();

		m_UIRS->m_RequestLoadFile = [this](const char* filename) { m_RequestLoadFile = filename; m_bMergeFile = false; };
		m_UIRS->m_RequestMergeFile = [this](const char* filename) { m_RequestLoadFile = filename; m_bMergeFile = true; };
		m_UIRS->m_RequestClose = [this] { m_RequestClose = true; };
		m_UIRS->m_RequestQuit = [this] { m_RequestQuit = true; };
		m_UIRS->Init(m_Window, m_Scene.get_weak(), m_MainRenderView.get_weak(), &m_CameraController);

		m_CameraController.SetWindow(m_Window);
		m_CameraController.SetCamera(m_MainCamera);

		// Load file
		{
			std::string path = GetStartupArgString("load").value_or({});
			if (!path.empty())
			{
				m_RequestLoadFile = path;
			}
			else
			{
				const alm::aabox3f bounds{ float3{-1.f}, float3{1.f} };
				m_MainCamera->SetPosition(float3{ -1000.f, 500.f, 1000.f });
				m_MainCamera->Frame(bounds);
			}
		}

		auto sun = CreateOrSetSun(false);

		return true;
	}

	bool Update(float deltaTime) override
	{
		if (!m_RequestLoadFile.empty())
		{
			std::string ext{ alm::GetExtensionFromPath(m_RequestLoadFile) };
			std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
			std::expected<alm::unique<alm::gfx::SceneGraphNode>, std::string> importResult;
			if (ext == "gltf" || ext == "glb")
			{
				importResult = alm::gfx::ImportGlTF(m_RequestLoadFile.c_str(), m_DeviceManager.get());
			}
			else if (ext == "fbx")
			{
				importResult = alm::gfx::ImportFBX(m_RequestLoadFile.c_str(), m_DeviceManager.get());
			}
			else
			{
				importResult = std::unexpected("Unknown Scene file format");
			}

			if (importResult)
			{
				m_UIRS->AddRecentFile(m_RequestLoadFile.c_str());

				auto rootNode = m_Scene->GetSceneGraph()->GetRoot();
				if (!m_bMergeFile)
				{
					while (rootNode->GetChildrenCount() > 0)
					{
						rootNode->RemoveChild(rootNode->GetChild(0));
					}
				}
				alm::weak<alm::gfx::SceneGraphNode> node =
					m_Scene->GetSceneGraph()->GetRoot()->AddChild(std::move(*importResult));

				m_Scene->RefreshSceneGraph(); // For bounds update

				const alm::aabox3f& bounds = m_Scene->GetSceneGraph()->GetRoot()->GetWorldBounds(alm::gfx::SceneContentType::Meshes);
				if (bounds.valid())
				{
					const float radius = glm::length(bounds.diagonal()) / 2.f;
					m_MainCamera->SetZNear(std::min(radius * 0.05f, 0.1f));

					m_MainCamera->SetPosition(float3{ -1000.f, 500.f, 1000.f });
					m_MainCamera->Frame(bounds);

					m_CameraController.SetSpeed(radius * 1.f);
				}

				if (!m_bMergeFile)
				{
					const auto& sceneCameras = m_Scene->GetSceneGraph()->GetSceneCameras();
					if (!sceneCameras.empty())
						alm::gfx::AdoptCamera(*m_MainCamera, **sceneCameras.begin());
				}

				CreateOrSetSun(false);
				RefreshUIData();

				m_Scene->GetSceneGraph()->LogGraph();
			}
			else
			{
				m_UIRS->ShowErrorModal(std::format("Error importing file '{}': {}", m_RequestLoadFile, importResult.error()));
			}
			m_RequestLoadFile.clear();
		}

		if (m_RequestClose)
		{
			auto rootNode = m_Scene->GetSceneGraph()->GetRoot();
			while (rootNode->GetChildrenCount() > 0)
			{
				rootNode->RemoveChild(rootNode->GetChild(0));
			}

			m_RequestClose = false;
		}

		// Camera movement
		m_CameraController.Update(deltaTime);

		// Update UI
		m_UIRS->AddBottomBarText(std::format("Cam speed: {:1.1f}", m_CameraController.GetSpeed()));
		m_UIRS->AddBottomBarText(std::format("Cam pos: {{{:1.1f}, {:1.1f}, {:1.1f}}}",
			m_MainCamera->GetPosition().x, m_MainCamera->GetPosition().y, m_MainCamera->GetPosition().z));

		if (m_RequestQuit)
			return false;

		return true;
	}

	void Shutdown() override
	{
		m_CompositeRS.reset();
		m_TonemappingRS.reset();
		m_BloomRS.reset();
		m_SSAORS.reset();
		m_SimpleSkyRS.reset();
		m_ShadowmapRS.reset();
		m_UIRS.reset();
	}

	void OnSDLEvent(const SDL_Event& event) override
	{
		switch (event.type)
		{
		case SDL_EVENT_KEY_DOWN:
		{
			switch (event.key.key)
			{
			case SDLK_KP_PLUS:
			{
				float speed = m_CameraController.GetSpeed();
				float magnitude = powf(10.f, floorf(log10f(speed)));
				speed += magnitude * 0.1f;

				m_CameraController.SetSpeed(speed);
			} break;

			case SDLK_KP_MINUS:
			{
				float speed = m_CameraController.GetSpeed();
				float magnitude = powf(10.f, floorf(log10f(speed)));
				speed -= magnitude * 0.1f;
				speed = std::max(speed, 0.01f);

				m_CameraController.SetSpeed(speed);
			} break;
			}
		} break;
		}

		const bool* keyboardState = SDL_GetKeyboardState(NULL);
		const bool ctrlPressed = keyboardState[SDL_SCANCODE_LCTRL] || keyboardState[SDL_SCANCODE_RCTRL];
		if (!ctrlPressed)
		{
			m_CameraController.OnSDLEvent(event);
		}
		else
		{
			m_CameraController.Stop();
		}
	}

	alm::gfx::RenderStageTypeID GetUIRenderStageType() const override { return StructureUI::StaticType(); }

private:

	std::shared_ptr<StructureUI> m_UIRS;
	std::shared_ptr<alm::gfx::ShadowmapRenderStage> m_ShadowmapRS;
	std::shared_ptr<alm::gfx::SimpleSkyRenderStage> m_SimpleSkyRS;
	std::shared_ptr<alm::gfx::SSAORenderStage> m_SSAORS;
	std::shared_ptr<alm::gfx::BloomRenderStage> m_BloomRS;
	std::shared_ptr<alm::gfx::ToneMappingRenderStage> m_TonemappingRS;
	std::shared_ptr<alm::gfx::CompositeRenderStage> m_CompositeRS;
	std::shared_ptr<alm::gfx::DebugRenderStage> m_DebugRS;
	std::shared_ptr<alm::gfx::DeferredLightingRenderStage> m_LightingRS;

	alm::fw::CameraController m_CameraController;

	std::string m_RequestLoadFile;
	bool m_bMergeFile = false;
	bool m_RequestClose = false;
	bool m_RequestQuit = false;	
};

std::unique_ptr<alm::fw::FrameworkApp> CreateApp()
{
	return std::unique_ptr<alm::fw::FrameworkApp>{ new AlmostViewerApp };
}
