// "Settings" window (View > Settings): render modes, camera, debug views, material
// channels, SSAO, bloom, exposure and tonemapping. The Shadowmap, Directional
// light and Ambient sections live in the shared CommonWidgets, shown by this
// window and by the Atmosphere/Lighting window.

#include "Framework/FrameworkPCH.h"
#include "Framework/CameraController.h"
#include "Framework/UI/SettingsWindow.h"
#include "Framework/UI/LuminanceHistogramWindow.h"
#include "Framework/UI/FrameworkUI.h"
#include "Framework/UI/FrameworkUIWidgets.h"
#include "Gfx/RenderView.h"
#include "Gfx/RenderGraph.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/Camera.h"
#include "Gfx/RenderStages/DeferredLightingRenderStage.h"
#include "Gfx/RenderStages/BloomRenderStage.h"
#include "Gfx/RenderStages/ExposureRenderStage.h"
#include "RHI/Device.h"

void alm::fw::SettingsWindow::Build()
{
    if (!m_Open)
        return;

    ImGui::SetNextWindowSize(ImVec2(500, 400), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("Settings", &m_Open, ImGuiWindowFlags_None))
    {
        ImGui::End();
        return;
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    const float availWidth = ImGui::GetContentRegionAvail().x - style.ItemSpacing.x * 2;

    BuildRenderModesSettings();
    BuildCameraSettings(availWidth);
    BuildDebugViewSettings(availWidth);
    m_UI.GetShadowmapWidget().Build(availWidth);
    m_UI.GetDirectionalLightWidget().Build(availWidth);
    m_UI.GetAmbientLightWidget().Build(availWidth);
    BuildMaterialChannelsSettings(availWidth);
    BuildSSAOSettings(availWidth);
    BuildBloomSettings(availWidth);
    BuildExposureSettings(availWidth);
    BuildTonemappingSettings(availWidth);

    ImGui::End();
}

void alm::fw::SettingsWindow::BuildRenderModesSettings()
{
    if (ImGui::CollapsingHeader("Render modes", ImGuiTreeNodeFlags_None))
    {
        auto renderGraph = m_UI.GetUIRenderView()->GetRenderGraph();
        std::vector<std::string> renderModes = renderGraph->GetRenderModes();
        int selectedIdx = 0;
        for (int i = 0; i < renderModes.size(); ++i)
        {
            if (renderModes[i] == renderGraph->GetCurrentRenderMode())
            {
                selectedIdx = i;
                break;
            }
        }

        if (ImGui::BeginListBox("##RenderModesListBox"))
        {
            for (int n = 0; n < renderModes.size(); n++)
            {
                const bool is_selected = (n == selectedIdx);
                if (ImGui::Selectable(renderModes[n].c_str(), is_selected))
                    selectedIdx = n;
                // Set the initial focus when opening the combo (scrolling + keyboard navigation focus)
                if (is_selected)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndListBox();
        }

        if (renderModes[selectedIdx] != renderGraph->GetCurrentRenderMode())
            m_UI.FrameworkData.RequestedRenderMode = renderModes[selectedIdx];
    }
}

void alm::fw::SettingsWindow::BuildCameraSettings(float availWidth)
{
    if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_None))
    {
        auto camera = m_UI.GetUIRenderView()->GetCamera();

        // Position
        float3 pos = camera->GetPosition();
        if (ImGui::InputFloat3("Position", (float*)&pos))
        {
            camera->SetPosition(pos);
        }

        // Direction
        float yaw = camera->GetYaw();
        float pitch = camera->GetPitch();
        float roll = camera->GetRoll();

        if (ImGui::SliderAngle("Yaw", &yaw, -180.0f, 180.0f))
            camera->SetYaw(yaw);
        if (ImGui::SliderAngle("Pitch", &pitch, -90.0f, 90))
            camera->SetPitch(pitch);
        if (ImGui::SliderAngle("Roll", &roll, -180, 180.f))
            camera->SetRoll(roll);

        // FOV
        float fov = camera->GetVerticalFOV();
        if (ImGui::SliderAngle("FOV", &fov, 0.f, 180.f))
        {
            camera->SetVerticalFov(fov);
        }

        // 3 elements in a row
        float itemWidth = availWidth / 4;

        // Near plane
        ImGui::SetNextItemWidth(itemWidth);
        float znear = camera->GetZNear();
        if (ImGui::InputFloat("Near", &znear, 0.f, 0.f, "%.3f", 0))
        {
            camera->SetZNear(znear);
        }

        // Speed 
        if (auto* cameraController = m_UI.GetCameraController())
        {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(itemWidth);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + itemWidth / 2.f);
            float speed = cameraController->GetSpeed();
            if (ImGui::InputFloat("Speed", &speed, 0.f, 0.f, "%.3f", 0))
            {
                cameraController->SetSpeed(speed);
            }
        }
    }
}

void alm::fw::SettingsWindow::BuildDebugViewSettings(float availWidth)
{
    if (ImGui::CollapsingHeader("Debug view", ImGuiTreeNodeFlags_None))
    {
        ImGui::Checkbox("Mesh BBoxes", &m_UI.FrameworkData.Debug.ShowMeshBBoxes);
        ImGui::SameLine(availWidth / 2);
        ImGui::Checkbox("Light BBoxes", &m_UI.FrameworkData.Debug.ShowLightBBoxes);
        ImGui::Checkbox("Heightmap BBoxes", &m_UI.FrameworkData.Debug.ShowHeightmapBBoxes);
    }
}

void alm::fw::SettingsWindow::BuildMaterialChannelsSettings(float availWidth)
{
    if (ImGui::CollapsingHeader("Material channels"))
    {
        auto& data = m_UI.FrameworkData;
        if (ImGui::RadioButton("Disabled##matDisabled", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::Disabled))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::Disabled;
        if (ImGui::RadioButton("Base Color##matBaseColor", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::BaseColor))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::BaseColor;
        if (ImGui::RadioButton("Metalness##matMetalness", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::Metalness))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::Metalness;
        if (ImGui::RadioButton("Anisotropy##matAnisotropy", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::Anisotropy))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::Anisotropy;
        if (ImGui::RadioButton("Roughness##matRoughness", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::Roughness))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::Roughness;
        if (ImGui::RadioButton("Scattering##matScattering", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::Scattering))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::Scattering;
        if (ImGui::RadioButton("Translucency##matTranslucency", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::Translucency))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::Translucency;
        if (ImGui::RadioButton("Normal Map##matNormalMap", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::NormalMap))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::NormalMap;
        if (ImGui::RadioButton("Occlusion Map##matOcclusionMap", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::OcclusionMap))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::OcclusionMap;
        if (ImGui::RadioButton("Emissive##matEmissive", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::Emissive))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::Emissive;
        if (ImGui::RadioButton("Specular F0##matSpecularF0", data.MatChannel == alm::gfx::DeferredLightingRenderStage::MaterialChannel::SpecularF0))
            data.MatChannel = alm::gfx::DeferredLightingRenderStage::MaterialChannel::SpecularF0;
    }
}

void alm::fw::SettingsWindow::BuildSSAOSettings(float availWidth)
{
    if (ImGui::CollapsingHeader("SSAO"))
    {
        auto& ssao = m_UI.FrameworkData.SSAO;

        ImGui::SetNextItemWidth(availWidth / 2);
        ImGui::Checkbox("Enabled##SSAO", &ssao.Enabled);
        ImGui::SameLine(availWidth / 2);
        ImGui::SetNextItemWidth(availWidth / 2);
        ImGui::Checkbox("Show##SSAO", &ssao.View);

        ImGui::InputFloat("Radius##SSAO", &ssao.Radius);
        ImGui::InputFloat("Power##SSAO", &ssao.Power);
        ImGui::InputFloat("Bias##Bias", &ssao.Bias);
    }
}

void alm::fw::SettingsWindow::BuildBloomSettings(float availWidth)
{
    if (ImGui::CollapsingHeader("Bloom"))
    {
        auto bloomRS = m_UI.GetUIRenderView()->GetRenderGraph()->GetRenderStage<alm::gfx::BloomRenderStage>();
        if (!bloomRS)
        { 
            ImGui::TextUnformatted("No BloomRenderStage present");
            return; 
        }

        bool enabled = bloomRS->IsBloomEnabled();
        if (ImGui::Checkbox("Enabled##Bloom", &enabled))
        {
            bloomRS->SetBloomEnabled(enabled);
        }

        float radius = bloomRS->GetFilterRadius();
        if (ImGui::InputFloat("Radius##Bloom", &radius))
        {
            bloomRS->SetFilterRadius(radius);
        }

        float internalBlend = bloomRS->GetInternalBlend();
        if (ImGui::InputFloat("Internal Blend##Bloom", &internalBlend))
        {
            internalBlend = alm::saturate(internalBlend);
            bloomRS->SetInternalBlend(internalBlend);
        }

        float strength = bloomRS->GetStrength();
        if (ImGui::InputFloat("Strength##Bloom", &strength))
        {
            strength = alm::saturate(internalBlend);
            bloomRS->SetStrength(strength);
        }

        // Calc whats the max mip chain
        alm::rhi::TextureHandle tex = m_UI.GetUIRenderView()->GetRenderGraph()->GetTexture("SceneColor");
        int maxMips = static_cast<int>(std::floor(std::log2((std::max)(tex->GetDesc().width, tex->GetDesc().height))));

        int mipChainL = bloomRS->GetMipChainLength();
        if (ImGui::SliderInt("Mip Chain Length##Bloom", &mipChainL, 1, maxMips))
        {
            bloomRS->SetMipChainLength(mipChainL);
        }
    }
}

void alm::fw::SettingsWindow::BuildExposureSettings(float availWidth)
{
    if (ImGui::CollapsingHeader("Exposure"))
    {
        auto& exposure = m_UI.FrameworkData.Exposure;

        if (ImGui::RadioButton("Manual##Exposure", exposure.ModeIdx == 0))
            exposure.ModeIdx = 0;
        ImGui::SameLine(0.f, availWidth / 4);
        if (ImGui::RadioButton("Auto##Exposure", exposure.ModeIdx == 1))
            exposure.ModeIdx = 1;
        ImGui::Spacing();

        if (exposure.ModeIdx == 0) // manual
        {
            ImGui::SliderFloat("EV100##Exposure", &exposure.EV100, -6.f, 16.f, "%.1f");

            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);

            // Readout: scene middle gray luminance for this EV100 and the resulting exposure scalar
            const float sceneMiddleGrayNits = 0.125f * exp2(exposure.EV100);
            ImGui::Text("Scene middle gray: %.1f nits", sceneMiddleGrayNits);
            ImGui::Text("Exposure: %g", (exposure.MiddleGrayNits / m_UI.FrameworkData.Tonemapping.PaperWhiteNits)
                / sceneMiddleGrayNits);
            ImGui::PopStyleColor();
            ImGui::Spacing();
        }

        // Luminance
        if (exposure.ModeIdx == 1) // auto
        {
            const float minLogLuminance = -20.f;
            const float maxLogLuminance = 0.f;
            ImGui::SliderScalar("Min log luminance", ImGuiDataType_Float, &exposure.MinLogLuminance,
                &minLogLuminance, &maxLogLuminance, "%.3f");

            const float minLogRange = 0.f;
            const float maxLogRange = 36.f;
            ImGui::SliderScalar("Log luminance range", ImGuiDataType_Float, &exposure.LogLuminanceRange,
                &minLogRange, &maxLogRange, "%.3f");

            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            const float minLum = exp2(exposure.MinLogLuminance);
            const float maxLum = minLum * std::exp2(exposure.LogLuminanceRange);
            ImGui::Text("Luminance [%1.6f .. %1.6f]", minLum, maxLum);
            ImGui::PopStyleColor();

            ImGui::Spacing();

            // Readout: EV100 the auto exposure is effectively using (inverse of L = 0.125 * 2^EV100)
            auto exposureRS = m_UI.GetUIRenderView()->GetRenderGraph()->GetRenderStage<alm::gfx::ExposureRenderStage>();
            if (exposureRS)
            {
                const alm::gfx::ExposureRenderStage::Stats& stats = exposureRS->GetStats();
                const float ev100 = std::log2(std::max(stats.avgLuminance, 1e-8f) * 8.f);
                ImGui::Text("Effective EV100: %.2f", ev100);
                ImGui::Text("Exposure: %g", (exposure.MiddleGrayNits / m_UI.FrameworkData.Tonemapping.PaperWhiteNits)
                    / std::max(stats.avgLuminance, 1e-8f));
            }

            ImGui::Spacing();
        }

        if (exposure.ModeIdx == 1) // auto
        {
            ImGui::SliderFloat("Exposure Compensation (EV)", &exposure.CompensationStops, -4.f, 4.f, "%.1f");
            ImGui::Spacing();
        }

        alm::rhi::ColorSpace colorSpace = m_UI.GetDeviceManager()->GetDisplaySettings()->GetColorSpace();
        if (colorSpace != alm::rhi::ColorSpace::SRGB)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            ImGui::Text("Middle gray (pre-tonemap): %.1f nits", exposure.MiddleGrayNits);
            ImGui::PopStyleColor();
            ImGui::Spacing();
        }

        if (exposure.ModeIdx == 1) // auto
        {
            ImGui::InputFloat("Dark to light adaptation speed", &exposure.AdaptationUpSpeed);
            ImGui::InputFloat("Light to dark adaptation speed", &exposure.AdaptationDownSpeed);
            ImGui::Spacing();
        }

        if (ImGui::Button("View Histogram"))
        {
            if (auto* histogram = m_UI.GetWindow<LuminanceHistogramWindow>())
                histogram->SetOpen(true);
        }
    }
}

void alm::fw::SettingsWindow::BuildTonemappingSettings(float availWidth)
{
    if (ImGui::CollapsingHeader("Tonemapping"))
    {
        ImGui::Checkbox("Enabled##Tonemapping", &m_UI.FrameworkData.Tonemapping.Enabled);

        alm::rhi::ColorSpace colorSpace = m_UI.GetDeviceManager()->GetDisplaySettings()->GetColorSpace();
        ImGui::SameLine(0.f, availWidth / 8);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
        switch (colorSpace)
        {
        case alm::rhi::ColorSpace::SRGB:
            TextRightAligned("Color Space: SDR");
            break;
        case alm::rhi::ColorSpace::HDR10_ST2084:
            TextRightAligned("Color Space: HDR10");
            break;
        case alm::rhi::ColorSpace::HDR_LINEAR:
            TextRightAligned("Color Space: scRGB");
            break;
        }
        ImGui::PopStyleColor();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const char* tonemappers[2] = { "ACES", "GT7" };
        ImGui::Combo("Tonemapper", &m_UI.FrameworkData.Tonemapping.TonemapperIdx, tonemappers, 2);

        if (colorSpace != alm::rhi::ColorSpace::SRGB)
        {
            ImGui::SliderFloat("Paper White Nits", &m_UI.FrameworkData.Tonemapping.PaperWhiteNits, 0.f,
                m_UI.GetDeviceManager()->GetDisplaySettings()->GetColorCaps().MaxFullFrameLuminanceNits);
        }
    }
}

